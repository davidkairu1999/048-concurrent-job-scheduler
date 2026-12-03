#include "faults.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static FaultStats stats;
static size_t allocation_failure, thread_failure, join_failure, join_calls;
static pthread_t handles[8];
static int joined[8];

static void lock(void) { if (pthread_mutex_lock(&mutex) != 0) abort(); }
static void unlock(void) { if (pthread_mutex_unlock(&mutex) != 0) abort(); }
void fault_reset(void)
{
    lock();
    if (stats.outstanding != 0) { fputs("reset with owned threads outstanding\n", stderr); abort(); }
    memset(&stats, 0, sizeof(stats)); memset(joined, 0, sizeof(joined));
    allocation_failure = thread_failure = join_failure = join_calls = 0;
    unlock();
}
void fault_allocation_at(size_t call) { lock(); allocation_failure = call; unlock(); }
void fault_thread_at(size_t call) { lock(); thread_failure = call; unlock(); }
void fault_join_at(size_t call) { lock(); join_failure = call; unlock(); }
FaultStats fault_stats(void) { lock(); FaultStats copy = stats; unlock(); return copy; }
static int allocation_fails(void)
{
    lock(); ++stats.allocations;
    int fail = allocation_failure != 0 && stats.allocations == allocation_failure;
    unlock(); if (fail) errno = ENOMEM; return fail;
}
void *test_malloc(size_t bytes) { return allocation_fails() ? NULL : malloc(bytes); }
void *test_calloc(size_t count, size_t bytes) { return allocation_fails() ? NULL : calloc(count, bytes); }
int test_pthread_create(pthread_t *thread, const pthread_attr_t *attributes,
                        void *(*entry)(void *), void *context)
{
    lock(); ++stats.creates;
    int fail = thread_failure != 0 && stats.creates == thread_failure;
    unlock();
    if (fail) return EAGAIN;
    int status = pthread_create(thread, attributes, entry, context);
    if (status == 0) {
        lock();
        if (stats.created >= sizeof(handles) / sizeof(handles[0])) abort();
        handles[stats.created++] = *thread; ++stats.outstanding;
        unlock();
    }
    return status;
}
int test_pthread_join(pthread_t thread, void **result)
{
    lock(); ++join_calls;
    int fail = join_failure != 0 && join_calls == join_failure;
    unlock();
    if (fail) return EAGAIN;
    int status = pthread_join(thread, result);
    lock();
    if (status == 0) {
        size_t index;
        for (index = 0; index < stats.created; ++index)
            if (!joined[index] && pthread_equal(handles[index], thread)) break;
        if (index == stats.created) ++stats.invalid_joins;
        else { joined[index] = 1; ++stats.joined; --stats.outstanding; }
    }
    unlock(); return status;
}
