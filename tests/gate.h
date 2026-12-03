#ifndef P100_JOBS_GATE_H
#define P100_JOBS_GATE_H
#include "jobs.h"
#include <stddef.h>
#include <stdint.h>
typedef struct {
    size_t entered, active, max_active, completed;
    int unknown_id;
    size_t hits[JOBS_MAX_JOBS];
} GateStats;
void gate_reset(const JobSpec *specs, size_t count, int hold);
int gate_wait_entered(size_t count);
void gate_release(size_t tokens);
void gate_release_all(void);
GateStats gate_stats(void);
int test_job_execute(const JobSpec *spec, uint64_t *value);
#endif
