#ifndef P100_JOBS_FAULTS_H
#define P100_JOBS_FAULTS_H
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
typedef struct {
    size_t allocations, creates, created, joined, outstanding, invalid_joins;
} FaultStats;
void fault_reset(void);
void fault_allocation_at(size_t call);
void fault_thread_at(size_t call);
void fault_join_at(size_t call);
FaultStats fault_stats(void);
void *test_malloc(size_t bytes);
void *test_calloc(size_t count, size_t bytes);
int test_pthread_create(pthread_t *thread, const pthread_attr_t *attributes,
                        void *(*entry)(void *), void *context);
int test_pthread_join(pthread_t thread, void **result);
#ifdef P100_FAULT_WRAP
#define malloc test_malloc
#define calloc test_calloc
#define pthread_create test_pthread_create
#define pthread_join test_pthread_join
#endif
#endif
