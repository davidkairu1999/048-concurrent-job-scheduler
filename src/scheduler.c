#include "jobs.h"
#include "job_ops.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

struct JobsImpl {
    pthread_mutex_t mutex;
    pthread_cond_t ready;
    pthread_t threads[JOBS_MAX_WORKERS];
    unsigned char joined[JOBS_MAX_WORKERS];
    size_t created, capacity, count, queued, dispatched;
    size_t queue[JOBS_MAX_QUEUE];
    JobResult results[JOBS_MAX_JOBS];
    int started, closing, finished, worker_error;
    JobsStatus finish_status;
};

/* All queue selection and ordinals occur under the one scheduler mutex. */
static size_t take_job(struct JobsImpl *pool)
{
    size_t best = 0;
    for (size_t i = 1; i < pool->queued; ++i) {
        size_t candidate = pool->queue[i], chosen = pool->queue[best];
        if (pool->results[candidate].spec.priority > pool->results[chosen].spec.priority ||
            (pool->results[candidate].spec.priority == pool->results[chosen].spec.priority &&
             candidate < chosen)) best = i;
    }
    size_t job = pool->queue[best];
    for (size_t i = best + 1; i < pool->queued; ++i) pool->queue[i - 1] = pool->queue[i];
    --pool->queued;
    pool->results[job].state = JOB_RUNNING;
    pool->results[job].dispatch_ordinal = ++pool->dispatched;
    return job;
}

static void *worker(void *argument)
{
    struct JobsImpl *pool = argument;
    if (pthread_mutex_lock(&pool->mutex) != 0) return NULL;
    for (;;) {
        while ((!pool->started || pool->queued == 0) && !pool->closing) {
            if (pthread_cond_wait(&pool->ready, &pool->mutex) != 0) {
                pool->worker_error = 1;
                (void)pthread_mutex_unlock(&pool->mutex);
                return NULL;
            }
        }
        if (pool->queued == 0 && pool->closing) break;
        size_t index = take_job(pool);
        JobSpec job = pool->results[index].spec;
        (void)pthread_mutex_unlock(&pool->mutex);

        uint64_t value = 0;
        int error = job_execute(&job, &value);

        if (pthread_mutex_lock(&pool->mutex) != 0) return NULL;
        pool->results[index].value = error == 0 ? value : 0;
        pool->results[index].error = error;
        pool->results[index].state = error == 0 ? JOB_SUCCEEDED : JOB_FAILED;
    }
    (void)pthread_mutex_unlock(&pool->mutex);
    return NULL;
}

static JobsStatus join_threads(struct JobsImpl *pool)
{
    JobsStatus status = JOBS_OK;
    for (size_t i = 0; i < pool->created; ++i) {
        if (pool->joined[i]) continue;
        if (pthread_join(pool->threads[i], NULL) == 0) pool->joined[i] = 1;
        else status = JOBS_THREAD_ERROR;
    }
    if (status != JOBS_OK) return status;
    pool->finished = 1;
    if (pool->worker_error) status = JOBS_THREAD_ERROR;
    for (size_t i = 0; i < pool->count; ++i)
        if (pool->results[i].state != JOB_SUCCEEDED && pool->results[i].state != JOB_FAILED)
            status = JOBS_THREAD_ERROR;
    pool->finish_status = status;
    return status;
}

JobsStatus jobs_init(Jobs *jobs, size_t workers, size_t capacity)
{
    if (jobs == NULL || jobs->impl != NULL || workers == 0 || workers > JOBS_MAX_WORKERS ||
        capacity == 0 || capacity > JOBS_MAX_QUEUE) return JOBS_INVALID;
    struct JobsImpl *pool = calloc(1, sizeof(*pool));
    if (pool == NULL) return JOBS_NO_MEMORY;
    if (pthread_mutex_init(&pool->mutex, NULL) != 0) { free(pool); return JOBS_THREAD_ERROR; }
    if (pthread_cond_init(&pool->ready, NULL) != 0) {
        (void)pthread_mutex_destroy(&pool->mutex);
        free(pool);
        return JOBS_THREAD_ERROR;
    }
    pool->capacity = capacity;
    for (size_t i = 0; i < workers; ++i) {
        if (pthread_create(&pool->threads[i], NULL, worker, pool) != 0) {
            (void)pthread_mutex_lock(&pool->mutex);
            pool->closing = pool->started = 1;
            (void)pthread_cond_broadcast(&pool->ready);
            (void)pthread_mutex_unlock(&pool->mutex);
            if (join_threads(pool) != JOBS_OK) {
                /* Keep ownership if an unexpected join failure prevents safe release. */
                jobs->impl = pool;
                return JOBS_THREAD_ERROR;
            }
            (void)pthread_cond_destroy(&pool->ready);
            (void)pthread_mutex_destroy(&pool->mutex);
            free(pool);
            return JOBS_THREAD_ERROR;
        }
        ++pool->created;
    }
    jobs->impl = pool;
    return JOBS_OK;
}

JobsStatus jobs_submit(Jobs *jobs, const JobSpec *job)
{
    if (jobs == NULL || jobs->impl == NULL || !jobs_spec_valid(job)) return JOBS_INVALID;
    struct JobsImpl *pool = jobs->impl;
    if (pthread_mutex_lock(&pool->mutex) != 0) return JOBS_THREAD_ERROR;
    JobsStatus status = JOBS_OK;
    if (pool->closing) status = JOBS_CLOSED;
    for (size_t i = 0; status == JOBS_OK && i < pool->count; ++i)
        if (strcmp(pool->results[i].spec.id, job->id) == 0) status = JOBS_INVALID;
    if (status == JOBS_OK && pool->count == JOBS_MAX_JOBS) status = JOBS_LIMIT;
    if (status == JOBS_OK && pool->queued == pool->capacity) status = JOBS_FULL;
    if (status == JOBS_OK) {
        size_t index = pool->count++;
        pool->results[index].spec = *job;
        pool->results[index].state = JOB_QUEUED;
        pool->queue[pool->queued++] = index;
        (void)pthread_cond_signal(&pool->ready);
    }
    (void)pthread_mutex_unlock(&pool->mutex);
    return status;
}

JobsStatus jobs_start(Jobs *jobs)
{
    if (jobs == NULL || jobs->impl == NULL) return JOBS_INVALID;
    struct JobsImpl *pool = jobs->impl;
    if (pthread_mutex_lock(&pool->mutex) != 0) return JOBS_THREAD_ERROR;
    JobsStatus status = pool->closing ? JOBS_CLOSED : JOBS_OK;
    if (status == JOBS_OK) {
        pool->started = 1;
        (void)pthread_cond_broadcast(&pool->ready);
    }
    (void)pthread_mutex_unlock(&pool->mutex);
    return status;
}

JobsStatus jobs_snapshot(Jobs *jobs, JobResult *out, size_t capacity, size_t *count)
{
    if (jobs == NULL || jobs->impl == NULL || out == NULL || count == NULL) return JOBS_INVALID;
    struct JobsImpl *pool = jobs->impl;
    if (pthread_mutex_lock(&pool->mutex) != 0) return JOBS_THREAD_ERROR;
    JobsStatus status = JOBS_OK;
    if (capacity < pool->count) status = JOBS_LIMIT;
    else {
        memcpy(out, pool->results, pool->count * sizeof(*out));
        *count = pool->count;
    }
    (void)pthread_mutex_unlock(&pool->mutex);
    return status;
}

JobsStatus jobs_finish(Jobs *jobs)
{
    if (jobs == NULL || jobs->impl == NULL) return JOBS_INVALID;
    struct JobsImpl *pool = jobs->impl;
    if (pool->finished) return pool->finish_status;
    if (pthread_mutex_lock(&pool->mutex) != 0) return JOBS_THREAD_ERROR;
    pool->closing = pool->started = 1;
    (void)pthread_cond_broadcast(&pool->ready);
    (void)pthread_mutex_unlock(&pool->mutex);
    return join_threads(pool);
}

JobsStatus jobs_destroy(Jobs *jobs)
{
    if (jobs == NULL) return JOBS_INVALID;
    if (jobs->impl == NULL) return JOBS_OK;
    struct JobsImpl *pool = jobs->impl;
    JobsStatus status = jobs_finish(jobs);
    if (!pool->finished) return JOBS_THREAD_ERROR;
    if (pthread_cond_destroy(&pool->ready) != 0) status = JOBS_THREAD_ERROR;
    if (pthread_mutex_destroy(&pool->mutex) != 0) status = JOBS_THREAD_ERROR;
    free(pool);
    jobs->impl = NULL;
    return status;
}
