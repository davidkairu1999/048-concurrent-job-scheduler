#ifndef PROJECT100_JOBS_H
#define PROJECT100_JOBS_H

#include <stddef.h>
#include <stdint.h>

#define JOBS_MAX_WORKERS 8U
#define JOBS_MAX_QUEUE 256U
#define JOBS_MAX_JOBS 256U
#define JOBS_ID_MAX 16U
#define JOBS_MAX_AMOUNT UINT64_C(1000000)
#define JOBS_MAX_PRIORITY 9U
#define JOBS_MAX_LINE 128U

typedef enum { JOB_SUM, JOB_XOR, JOB_FAIL } JobKind;
typedef enum { JOB_QUEUED, JOB_RUNNING, JOB_SUCCEEDED, JOB_FAILED } JobState;
typedef enum {
    JOBS_OK = 0,
    JOBS_INVALID,
    JOBS_FULL,
    JOBS_LIMIT,
    JOBS_CLOSED,
    JOBS_NO_MEMORY,
    JOBS_THREAD_ERROR
} JobsStatus;

typedef struct {
    char id[JOBS_ID_MAX + 1];
    unsigned priority;
    JobKind kind;
    uint64_t amount;
} JobSpec;

typedef struct {
    JobSpec spec;
    JobState state;
    uint64_t value;
    size_t dispatch_ordinal;
    int error;
} JobResult;

struct JobsImpl;
/* Zero-initialize. Single owner controls start/finish/destroy; do not copy live. */
typedef struct { struct JobsImpl *impl; } Jobs;

JobsStatus jobs_parse_spec(const char *line, JobSpec *out);
int jobs_spec_valid(const JobSpec *job);
JobsStatus jobs_init(Jobs *jobs, size_t workers, size_t capacity);
JobsStatus jobs_submit(Jobs *jobs, const JobSpec *job);
JobsStatus jobs_start(Jobs *jobs);
JobsStatus jobs_snapshot(Jobs *jobs, JobResult *out, size_t capacity, size_t *count);
JobsStatus jobs_finish(Jobs *jobs);
JobsStatus jobs_destroy(Jobs *jobs);

#endif
