#define _POSIX_C_SOURCE 200809L
#include "gate.h"
#include "job_ops.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static GateStats stats;
static JobSpec expected[JOBS_MAX_JOBS];
static size_t expected_count, permits;
static int blocked;
static void lock(void) { if (pthread_mutex_lock(&mutex) != 0) abort(); }
static void unlock(void) { if (pthread_mutex_unlock(&mutex) != 0) abort(); }
static void broadcast(void) { if (pthread_cond_broadcast(&changed) != 0) abort(); }
void gate_reset(const JobSpec *specs, size_t count, int hold)
{
    lock();
    if (stats.active != 0 || count > JOBS_MAX_JOBS) abort();
    memset(&stats, 0, sizeof(stats));
    if (count != 0) memcpy(expected, specs, count * sizeof(*specs));
    expected_count = count; permits = 0; blocked = hold;
    unlock();
}
int gate_wait_entered(size_t count)
{
    struct timespec deadline;
    if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) return 0;
    deadline.tv_sec += 5;
    lock();
    int status = 0;
    while (stats.entered < count && status == 0)
        status = pthread_cond_timedwait(&changed, &mutex, &deadline);
    int ready = stats.entered >= count;
    unlock(); return ready;
}
void gate_release(size_t tokens) { lock(); permits += tokens; broadcast(); unlock(); }
void gate_release_all(void) { lock(); blocked = 0; broadcast(); unlock(); }
GateStats gate_stats(void) { lock(); GateStats copy = stats; unlock(); return copy; }
int test_job_execute(const JobSpec *spec, uint64_t *value)
{
    lock();
    size_t index;
    for (index = 0; index < expected_count; ++index)
        if (strcmp(spec->id, expected[index].id) == 0) break;
    if (index == expected_count) stats.unknown_id = 1;
    else ++stats.hits[index];
    ++stats.entered; ++stats.active;
    if (stats.active > stats.max_active) stats.max_active = stats.active;
    broadcast();
    while (blocked && permits == 0)
        if (pthread_cond_wait(&changed, &mutex) != 0) abort();
    if (blocked) --permits;
    unlock();
    int result = job_execute(spec, value);
    lock(); --stats.active; ++stats.completed; broadcast(); unlock();
    return result;
}
