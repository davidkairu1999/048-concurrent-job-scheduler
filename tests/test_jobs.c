#define _POSIX_C_SOURCE 200809L
#include "jobs.h"
#include "job_ops.h"
#include "faults.h"
#include "gate.h"
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static size_t cases, checks;
#define CHECK(expression) do { ++checks; if (!(expression)) { \
    fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression); exit(1); \
} } while (0)

static JobSpec spec(size_t index, unsigned priority, JobKind kind, uint64_t amount)
{
    JobSpec job = {0};
    (void)snprintf(job.id, sizeof(job.id), "job%zu", index);
    job.priority = priority; job.kind = kind; job.amount = amount;
    return job;
}
static uint64_t expected_value(const JobSpec *job)
{
    uint64_t n = job->amount;
    if (job->kind == JOB_SUM) return n * (n + 1) / 2;
    if (job->kind == JOB_XOR) {
        switch (n % 4) { case 0: return n; case 1: return 1; case 2: return n + 1; default: return 0; }
    }
    return 0;
}
static int same_spec(const JobSpec *a, const JobSpec *b)
{
    return strcmp(a->id, b->id) == 0 && a->priority == b->priority &&
           a->kind == b->kind && a->amount == b->amount;
}
static int same_result(const JobResult *a, const JobResult *b)
{
    return same_spec(&a->spec, &b->spec) && a->state == b->state &&
           a->value == b->value && a->dispatch_ordinal == b->dispatch_ordinal && a->error == b->error;
}
static size_t snapshot(Jobs *jobs, JobResult *results)
{
    size_t count = SIZE_MAX;
    CHECK(jobs_snapshot(jobs, results, JOBS_MAX_JOBS, &count) == JOBS_OK);
    CHECK(count <= JOBS_MAX_JOBS);
    return count;
}
static void unchanged(Jobs *jobs, const JobResult *before, size_t expected)
{
    JobResult after[JOBS_MAX_JOBS];
    CHECK(snapshot(jobs, after) == expected);
    for (size_t i = 0; i < expected; ++i) CHECK(same_result(&before[i], &after[i]));
}
static void joined_all(size_t workers)
{
    FaultStats faults = fault_stats();
    CHECK(faults.created == workers && faults.joined == workers);
    CHECK(faults.outstanding == 0 && faults.invalid_joins == 0);
}
static void destroy(Jobs *jobs, size_t workers)
{
    CHECK(jobs_destroy(jobs) == JOBS_OK && jobs->impl == NULL);
    joined_all(workers);
    CHECK(jobs_destroy(jobs) == JOBS_OK);
}
static void terminal(Jobs *jobs, const JobSpec *expected, size_t count, int preload_order)
{
    JobResult results[JOBS_MAX_JOBS];
    int ordinal_seen[JOBS_MAX_JOBS + 1] = {0};
    CHECK(snapshot(jobs, results) == count);
    for (size_t i = 0; i < count; ++i) {
        CHECK(same_spec(&results[i].spec, &expected[i]));
        CHECK(results[i].state == (expected[i].kind == JOB_FAIL ? JOB_FAILED : JOB_SUCCEEDED));
        CHECK(results[i].error == (expected[i].kind == JOB_FAIL ? 1 : 0));
        CHECK(results[i].value == expected_value(&expected[i]));
        size_t ordinal = results[i].dispatch_ordinal;
        CHECK(ordinal > 0 && ordinal <= count && !ordinal_seen[ordinal]);
        ordinal_seen[ordinal] = 1;
        if (preload_order) {
            size_t rank = 1;
            for (size_t j = 0; j < count; ++j)
                if (expected[j].priority > expected[i].priority ||
                    (expected[j].priority == expected[i].priority && j < i)) ++rank;
            CHECK(ordinal == rank);
        }
    }
    GateStats gate = gate_stats();
    CHECK(!gate.unknown_id && gate.entered == count && gate.completed == count && gate.active == 0);
    for (size_t i = 0; i < count; ++i) CHECK(gate.hits[i] == 1);
}

static void parser_boundaries(void)
{
    JobSpec job;
    CHECK(jobs_parse_spec("  az_A-09\t9 SUM 1000000\r ", &job) == JOBS_OK);
    CHECK(strcmp(job.id, "az_A-09") == 0 && job.priority == 9 && job.kind == JOB_SUM && job.amount == 1000000);
    CHECK(jobs_parse_spec("0123456789abcdef 0 XOR 0", &job) == JOBS_OK);
    CHECK(jobs_parse_spec("failed 2 FAIL 0", &job) == JOBS_OK && job.kind == JOB_FAIL);
    const char *bad[] = {"", " ", "a 0 SUM", "a 0 SUM 1 extra", "a 0 sum 1", "a 0 EXEC 1",
        "a 10 SUM 1", "a -1 SUM 1", "a +1 SUM 1", "a 1 SUM -1", "a 1 SUM +1",
        "a 1 SUM 1000001", "a 1 SUM 18446744073709551616", "a 1 FAIL 1",
        "0123456789abcdefg 1 SUM 0", "bad.id 1 SUM 0", "a/evil 1 SUM 0", "a 1 SUM 1\n",
        "a 1 SUM 1\v", "a 1 SUM 1\x01", "a 1 SUM 1;", "a 1 XOR 0.1"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        memset(&job, 0xa5, sizeof(job)); JobSpec before; memcpy(&before, &job, sizeof(job));
        CHECK(jobs_parse_spec(bad[i], &job) == JOBS_INVALID);
        CHECK(memcmp(&job, &before, sizeof(job)) == 0);
    }
    char line[JOBS_MAX_LINE + 2];
    memset(line, ' ', sizeof(line)); memcpy(line, "a 0 SUM 0", 9); line[JOBS_MAX_LINE] = '\0';
    CHECK(jobs_parse_spec(line, &job) == JOBS_OK);
    line[JOBS_MAX_LINE] = ' '; line[JOBS_MAX_LINE + 1] = '\0';
    CHECK(jobs_parse_spec(line, &job) == JOBS_INVALID);
    CHECK(jobs_parse_spec(NULL, &job) == JOBS_INVALID && jobs_parse_spec("a 0 SUM 0", NULL) == JOBS_INVALID);
    CHECK(!jobs_spec_valid(NULL));
    job = spec(0, 0, JOB_SUM, 0); memset(job.id, 'a', sizeof(job.id));
    CHECK(!jobs_spec_valid(&job));
}

static void operation_results(void)
{
    const uint64_t amounts[] = {0, 1, 2, 3, 4, 15, 100, JOBS_MAX_AMOUNT};
    for (int kind = JOB_SUM; kind <= JOB_XOR; ++kind)
        for (size_t i = 0; i < sizeof(amounts) / sizeof(amounts[0]); ++i) {
            JobSpec job = spec(i, 0, (JobKind)kind, amounts[i]); uint64_t value = UINT64_MAX;
            CHECK(job_execute(&job, &value) == 0 && value == expected_value(&job));
        }
    JobSpec job = spec(0, 0, JOB_FAIL, 0); uint64_t value = 123;
    CHECK(job_execute(&job, &value) == 1 && value == 123);
    job = spec(0, 0, JOB_SUM, 0); job.kind = (JobKind)99;
    CHECK(job_execute(&job, &value) == 1 && value == 123);
    CHECK(job_execute(NULL, &value) == 1 && job_execute(&job, NULL) == 1);
}

static void lifecycle_and_bounds(void)
{
    Jobs jobs = {0}; JobSpec job = spec(0, 0, JOB_SUM, 0); JobResult result[1]; size_t count = 99;
    CHECK(jobs_init(NULL, 1, 1) == JOBS_INVALID);
    CHECK(jobs_init(&jobs, 0, 1) == JOBS_INVALID);
    CHECK(jobs_init(&jobs, JOBS_MAX_WORKERS + 1, 1) == JOBS_INVALID);
    CHECK(jobs_init(&jobs, 1, 0) == JOBS_INVALID);
    CHECK(jobs_init(&jobs, 1, JOBS_MAX_QUEUE + 1) == JOBS_INVALID && jobs.impl == NULL);
    CHECK(jobs_submit(&jobs, &job) == JOBS_INVALID);
    CHECK(jobs_start(&jobs) == JOBS_INVALID);
    CHECK(jobs_finish(&jobs) == JOBS_INVALID);
    CHECK(jobs_snapshot(&jobs, result, 1, &count) == JOBS_INVALID && count == 99);
    CHECK(jobs_destroy(&jobs) == JOBS_OK && jobs_destroy(NULL) == JOBS_INVALID);
    fault_reset(); gate_reset(NULL, 0, 0);
    CHECK(jobs_init(&jobs, 1, 1) == JOBS_OK);
    struct JobsImpl *owned = jobs.impl;
    CHECK(jobs_init(&jobs, 1, 1) == JOBS_INVALID && jobs.impl == owned);
    CHECK(jobs_submit(&jobs, NULL) == JOBS_INVALID);
    CHECK(jobs_snapshot(&jobs, result, 1, NULL) == JOBS_INVALID);
    CHECK(jobs_snapshot(&jobs, result, 1, &count) == JOBS_OK && count == 0);
    CHECK(jobs_start(&jobs) == JOBS_OK && jobs_start(&jobs) == JOBS_OK);
    CHECK(jobs_finish(&jobs) == JOBS_OK && jobs_finish(&jobs) == JOBS_OK);
    CHECK(jobs_start(&jobs) == JOBS_CLOSED && jobs_submit(&jobs, &job) == JOBS_CLOSED);
    destroy(&jobs, 1);
}

static void initial_gate_and_priority_fifo(void)
{
    const size_t worker_counts[] = {1, 3, 8};
    for (size_t run = 0; run < 3; ++run) {
        Jobs jobs = {0}; JobSpec specs[12]; JobResult before[JOBS_MAX_JOBS];
        for (size_t i = 0; i < 12; ++i)
            specs[i] = spec(i, (unsigned)((i * 7) % 10), i == 4 ? JOB_FAIL : JOB_SUM, i == 4 ? 0 : i);
        fault_reset(); gate_reset(specs, 12, 0);
        CHECK(jobs_init(&jobs, worker_counts[run], 12) == JOBS_OK);
        for (size_t i = 0; i < 12; ++i) CHECK(jobs_submit(&jobs, &specs[i]) == JOBS_OK);
        CHECK(snapshot(&jobs, before) == 12 && gate_stats().entered == 0);
        for (size_t i = 0; i < 12; ++i) {
            CHECK(same_spec(&before[i].spec, &specs[i]));
            CHECK(before[i].state == JOB_QUEUED && before[i].dispatch_ordinal == 0 && before[i].value == 0);
        }
        CHECK(jobs_start(&jobs) == JOBS_OK && jobs_finish(&jobs) == JOBS_OK);
        terminal(&jobs, specs, 12, 1);
        CHECK(gate_stats().max_active <= worker_counts[run]);
        destroy(&jobs, worker_counts[run]);
    }
}

static void gated_worker_limit_and_snapshots(void)
{
    const size_t workers = JOBS_MAX_WORKERS, count = 16;
    Jobs jobs = {0}; JobSpec specs[16]; JobResult results[JOBS_MAX_JOBS];
    for (size_t i = 0; i < count; ++i) specs[i] = spec(i, 1, JOB_XOR, i + 1);
    fault_reset(); gate_reset(specs, count, 1);
    CHECK(jobs_init(&jobs, workers, count) == JOBS_OK);
    for (size_t i = 0; i < count; ++i) CHECK(jobs_submit(&jobs, &specs[i]) == JOBS_OK);
    CHECK(jobs_start(&jobs) == JOBS_OK && gate_wait_entered(workers));
    CHECK(snapshot(&jobs, results) == count);
    for (size_t i = 0; i < count; ++i) {
        CHECK(results[i].state == (i < workers ? JOB_RUNNING : JOB_QUEUED));
        CHECK(results[i].dispatch_ordinal == (i < workers ? i + 1 : 0));
    }
    GateStats state = gate_stats();
    CHECK(state.active == workers && state.max_active == workers && state.completed == 0);
    JobResult small[2], saved[2]; memset(small, 0xa7, sizeof(small)); memcpy(saved, small, sizeof(small));
    size_t untouched = 123;
    CHECK(jobs_snapshot(&jobs, small, 2, &untouched) == JOBS_LIMIT);
    CHECK(untouched == 123 && memcmp(small, saved, sizeof(small)) == 0);
    gate_release(1); CHECK(gate_wait_entered(workers + 1));
    CHECK(snapshot(&jobs, results) == count);
    size_t running = 0, succeeded = 0, queued = 0;
    for (size_t i = 0; i < count; ++i) {
        running += results[i].state == JOB_RUNNING;
        succeeded += results[i].state == JOB_SUCCEEDED;
        queued += results[i].state == JOB_QUEUED;
    }
    CHECK(running == workers && succeeded == 1 && queued == count - workers - 1);
    gate_release_all(); CHECK(jobs_finish(&jobs) == JOBS_OK);
    terminal(&jobs, specs, count, 1); destroy(&jobs, workers);
}

static void saturation_and_rejected_state(void)
{
    Jobs jobs = {0}; JobSpec specs[4]; JobResult before[JOBS_MAX_JOBS];
    for (size_t i = 0; i < 4; ++i) specs[i] = spec(i, (unsigned)i, JOB_SUM, i);
    fault_reset(); gate_reset(specs, 4, 1);
    CHECK(jobs_init(&jobs, 2, 1) == JOBS_OK);
    JobSpec caller = specs[0]; CHECK(jobs_submit(&jobs, &caller) == JOBS_OK);
    memset(&caller, 0, sizeof(caller)); /* Submission must own a copy. */
    CHECK(snapshot(&jobs, before) == 1);
    CHECK(jobs_submit(&jobs, &specs[1]) == JOBS_FULL); unchanged(&jobs, before, 1);
    CHECK(jobs_start(&jobs) == JOBS_OK && gate_wait_entered(1));
    CHECK(jobs_submit(&jobs, &specs[1]) == JOBS_OK && gate_wait_entered(2));
    CHECK(jobs_submit(&jobs, &specs[2]) == JOBS_OK);
    CHECK(snapshot(&jobs, before) == 3);
    CHECK(jobs_submit(&jobs, &specs[3]) == JOBS_FULL); unchanged(&jobs, before, 3);
    CHECK(jobs_submit(&jobs, &specs[0]) == JOBS_INVALID); unchanged(&jobs, before, 3);
    JobSpec invalid = specs[3]; invalid.priority = JOBS_MAX_PRIORITY + 1;
    CHECK(jobs_submit(&jobs, &invalid) == JOBS_INVALID); unchanged(&jobs, before, 3);
    gate_release_all(); CHECK(jobs_finish(&jobs) == JOBS_OK);
    terminal(&jobs, specs, 3, 0);
    CHECK(gate_stats().hits[3] == 0 && gate_stats().max_active == 2);
    destroy(&jobs, 2);
}

typedef struct { Jobs *jobs; JobsStatus status; } Finisher;
static void *finish_thread(void *context)
{
    Finisher *finisher = context; finisher->status = jobs_finish(finisher->jobs); return NULL;
}
static void drain_before_start_and_close_admission(void)
{
    Jobs jobs = {0}; JobSpec specs[6]; JobResult results[JOBS_MAX_JOBS];
    for (size_t i = 0; i < 6; ++i) specs[i] = spec(i, 2, i == 2 ? JOB_FAIL : JOB_SUM, i == 2 ? 0 : i);
    fault_reset(); gate_reset(specs, 6, 1);
    CHECK(jobs_init(&jobs, 2, 6) == JOBS_OK);
    for (size_t i = 0; i < 6; ++i) CHECK(jobs_submit(&jobs, &specs[i]) == JOBS_OK);
    Finisher finisher = {&jobs, JOBS_INVALID}; pthread_t thread;
    CHECK(pthread_create(&thread, NULL, finish_thread, &finisher) == 0);
    CHECK(gate_wait_entered(2));
    CHECK(snapshot(&jobs, results) == 6 && results[0].state == JOB_RUNNING);
    JobSpec extra = spec(99, 9, JOB_SUM, 0);
    CHECK(jobs_submit(&jobs, &extra) == JOBS_CLOSED);
    gate_release_all(); CHECK(pthread_join(thread, NULL) == 0 && finisher.status == JOBS_OK);
    terminal(&jobs, specs, 6, 1);
    CHECK(jobs_finish(&jobs) == JOBS_OK); destroy(&jobs, 2);
    fault_reset(); gate_reset(NULL, 0, 0);
    CHECK(jobs_init(&jobs, 8, 1) == JOBS_OK);
    CHECK(jobs_finish(&jobs) == JOBS_OK); destroy(&jobs, 8);
}

static void total_job_bound(void)
{
    Jobs jobs = {0}; JobSpec specs[JOBS_MAX_JOBS]; JobResult before[JOBS_MAX_JOBS];
    for (size_t i = 0; i < JOBS_MAX_JOBS; ++i) specs[i] = spec(i, 1, JOB_XOR, i);
    fault_reset(); gate_reset(specs, JOBS_MAX_JOBS, 1);
    CHECK(jobs_init(&jobs, 8, JOBS_MAX_QUEUE) == JOBS_OK);
    for (size_t i = 0; i < JOBS_MAX_JOBS - 1; ++i) CHECK(jobs_submit(&jobs, &specs[i]) == JOBS_OK);
    CHECK(jobs_start(&jobs) == JOBS_OK && gate_wait_entered(8));
    CHECK(jobs_submit(&jobs, &specs[JOBS_MAX_JOBS - 1]) == JOBS_OK);
    CHECK(snapshot(&jobs, before) == JOBS_MAX_JOBS);
    JobSpec extra = spec(JOBS_MAX_JOBS, 9, JOB_SUM, 0);
    CHECK(jobs_submit(&jobs, &extra) == JOBS_LIMIT); unchanged(&jobs, before, JOBS_MAX_JOBS);
    gate_release_all(); CHECK(jobs_finish(&jobs) == JOBS_OK);
    terminal(&jobs, specs, JOBS_MAX_JOBS, 1); destroy(&jobs, 8);
}

static void allocation_failures(void)
{
    Jobs jobs = {0}; fault_reset(); gate_reset(NULL, 0, 0);
    CHECK(jobs_init(&jobs, 2, 4) == JOBS_OK);
    size_t allocations = fault_stats().allocations;
    CHECK(allocations > 0 && allocations <= 8); destroy(&jobs, 2);
    for (size_t fail = 1; fail <= allocations; ++fail) {
        fault_reset(); fault_allocation_at(fail);
        CHECK(jobs_init(&jobs, 2, 4) == JOBS_NO_MEMORY && jobs.impl == NULL);
        FaultStats stats = fault_stats();
        CHECK(stats.allocations == fail && stats.created == stats.joined && stats.outstanding == 0);
        CHECK(jobs_destroy(&jobs) == JOBS_OK);
        fault_reset(); CHECK(jobs_init(&jobs, 2, 4) == JOBS_OK); destroy(&jobs, 2);
    }
}

static void partial_thread_creation_failure_cleanup(void)
{
    for (size_t fail = 1; fail <= JOBS_MAX_WORKERS; ++fail) {
        Jobs jobs = {0}; fault_reset(); gate_reset(NULL, 0, 0); fault_thread_at(fail);
        CHECK(jobs_init(&jobs, JOBS_MAX_WORKERS, 16) == JOBS_THREAD_ERROR && jobs.impl == NULL);
        FaultStats stats = fault_stats();
        CHECK(stats.creates == fail); joined_all(fail - 1);
        CHECK(gate_stats().entered == 0 && jobs_destroy(&jobs) == JOBS_OK);
        fault_reset(); CHECK(jobs_init(&jobs, 1, 1) == JOBS_OK); destroy(&jobs, 1);
    }
    /* Failed joins retain ownership so a subsequent owner retry can finish safely. */
    Jobs jobs = {0}; fault_reset(); gate_reset(NULL, 0, 0);
    fault_thread_at(2); fault_join_at(1);
    CHECK(jobs_init(&jobs, 4, 4) == JOBS_THREAD_ERROR && jobs.impl != NULL);
    CHECK(fault_stats().outstanding == 1); destroy(&jobs, 1);
    fault_reset(); CHECK(jobs_init(&jobs, 4, 4) == JOBS_OK); fault_join_at(1);
    CHECK(jobs_finish(&jobs) == JOBS_THREAD_ERROR && jobs.impl != NULL);
    CHECK(fault_stats().outstanding == 1); destroy(&jobs, 4);
}

typedef struct { Jobs *jobs; JobSpec *specs; size_t count; int failed; } Producer;
static void *producer_thread(void *context)
{
    Producer *producer = context;
    for (size_t i = 0; i < producer->count; ++i)
        if (jobs_submit(producer->jobs, &producer->specs[i]) != JOBS_OK) producer->failed = 1;
    return NULL;
}
static void concurrent_producers(void)
{
    enum { PRODUCERS = 4, PER_PRODUCER = 16, COUNT = PRODUCERS * PER_PRODUCER };
    Jobs jobs = {0}; JobSpec specs[COUNT], admitted[COUNT]; JobResult before[JOBS_MAX_JOBS];
    Producer producers[PRODUCERS]; pthread_t threads[PRODUCERS]; int seen[COUNT] = {0};
    for (size_t i = 0; i < COUNT; ++i) specs[i] = spec(i, (unsigned)(i % 10), JOB_SUM, i);
    fault_reset(); gate_reset(specs, COUNT, 0);
    CHECK(jobs_init(&jobs, 4, COUNT) == JOBS_OK);
    for (size_t i = 0; i < PRODUCERS; ++i) {
        producers[i] = (Producer){&jobs, &specs[i * PER_PRODUCER], PER_PRODUCER, 0};
        CHECK(pthread_create(&threads[i], NULL, producer_thread, &producers[i]) == 0);
    }
    for (size_t i = 0; i < PRODUCERS; ++i)
        CHECK(pthread_join(threads[i], NULL) == 0 && !producers[i].failed);
    CHECK(snapshot(&jobs, before) == COUNT);
    for (size_t i = 0; i < COUNT; ++i) {
        size_t index;
        for (index = 0; index < COUNT; ++index) if (same_spec(&before[i].spec, &specs[index])) break;
        CHECK(index < COUNT && !seen[index]); seen[index] = 1; admitted[i] = before[i].spec;
    }
    CHECK(jobs_start(&jobs) == JOBS_OK && jobs_finish(&jobs) == JOBS_OK);
    terminal(&jobs, admitted, COUNT, 1); destroy(&jobs, 4);
}

typedef struct { Jobs *jobs; size_t count; int failed; } Observer;
static void *observer_thread(void *context)
{
    Observer *observer = context;
    JobResult before[JOBS_MAX_JOBS], after[JOBS_MAX_JOBS]; size_t count;
    if (jobs_snapshot(observer->jobs, before, JOBS_MAX_JOBS, &count) != JOBS_OK || count != observer->count) {
        observer->failed = 1; return NULL;
    }
    /* Bounded observations exercise concurrent snapshots, not a polling wait. */
    for (size_t repeat = 0; repeat < 200; ++repeat) {
        if (jobs_snapshot(observer->jobs, after, JOBS_MAX_JOBS, &count) != JOBS_OK || count != observer->count) {
            observer->failed = 1; return NULL;
        }
        int seen[JOBS_MAX_JOBS + 1] = {0};
        for (size_t i = 0; i < count; ++i) {
            if (!same_spec(&before[i].spec, &after[i].spec) || after[i].state < before[i].state ||
                after[i].state > JOB_FAILED || after[i].dispatch_ordinal > count) observer->failed = 1;
            size_t ordinal = after[i].dispatch_ordinal;
            if ((after[i].state == JOB_QUEUED) != (ordinal == 0)) observer->failed = 1;
            if (ordinal != 0 && ordinal <= count) {
                if (seen[ordinal]) observer->failed = 1;
                seen[ordinal] = 1;
            }
            if ((before[i].state == JOB_SUCCEEDED || before[i].state == JOB_FAILED) &&
                !same_result(&before[i], &after[i])) observer->failed = 1;
            before[i] = after[i];
        }
    }
    return NULL;
}
static void repeated_stress_and_live_observation(void)
{
    uint32_t random = UINT32_C(0x48c0ffee);
    const size_t worker_counts[] = {1, 2, 8};
    for (size_t repeat = 0; repeat < 30; ++repeat) {
        Jobs jobs = {0}; JobSpec specs[64]; size_t workers = worker_counts[repeat % 3];
        for (size_t i = 0; i < 64; ++i) {
            random = random * UINT32_C(1664525) + UINT32_C(1013904223);
            JobKind kind = i % 7 == 0 ? JOB_FAIL : (i % 2 == 0 ? JOB_SUM : JOB_XOR);
            specs[i] = spec(i, (unsigned)(random % 10), kind, kind == JOB_FAIL ? 0 : random % 501);
        }
        fault_reset(); gate_reset(specs, 64, 1);
        CHECK(jobs_init(&jobs, workers, 64) == JOBS_OK);
        for (size_t i = 0; i < 64; ++i) CHECK(jobs_submit(&jobs, &specs[i]) == JOBS_OK);
        CHECK(jobs_start(&jobs) == JOBS_OK && gate_wait_entered(workers));
        CHECK(gate_stats().active == workers && gate_stats().max_active == workers);
        Observer observer = {&jobs, 64, 0}; pthread_t thread;
        CHECK(pthread_create(&thread, NULL, observer_thread, &observer) == 0);
        gate_release_all(); CHECK(jobs_finish(&jobs) == JOBS_OK);
        CHECK(pthread_join(thread, NULL) == 0 && !observer.failed);
        terminal(&jobs, specs, 64, 1);
        CHECK(gate_stats().max_active == workers); destroy(&jobs, workers);
    }
}

static void run(const char *name, void (*test)(void))
{
    test(); ++cases; printf("ok %zu - %s\n", cases, name);
}
int main(void)
{
    run("strict parser and boundaries", parser_boundaries);
    run("independent SUM/XOR results and FAIL", operation_results);
    run("lifecycle and configuration bounds", lifecycle_and_bounds);
    run("initial gate, priority and FIFO dispatch ordinals", initial_gate_and_priority_fifo);
    run("eight held workers and coherent snapshots", gated_worker_limit_and_snapshots);
    run("queue saturation and rejected submission preservation", saturation_and_rejected_state);
    run("finish before start, admission closure and empty drain", drain_before_start_and_close_admission);
    run("total accepted job bound", total_job_bound);
    run("allocation failures and retry", allocation_failures);
    run("partial thread creation joins every owned worker", partial_thread_creation_failure_cleanup);
    run("concurrent producers with linearized FIFO", concurrent_producers);
    run("30 seeded stress repetitions and live snapshots", repeated_stress_and_live_observation);
    printf("unit cases: %zu; stress repetitions: 30; assertions: %zu passed\n", cases, checks);
    return 0;
}
