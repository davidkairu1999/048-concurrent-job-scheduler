#ifndef PROJECT100_JOB_OPS_H
#define PROJECT100_JOB_OPS_H

#include "jobs.h"

/* Closed allowlist dispatch, not a callback accepted from callers. */
int job_execute(const JobSpec *job, uint64_t *value);

#endif
