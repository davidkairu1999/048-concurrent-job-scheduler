#include "job_ops.h"

#include <string.h>

static int identifier(const char *id)
{
    size_t length = 0;
    while (length <= JOBS_ID_MAX && id[length] != '\0') {
        char c = id[length++];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0;
    }
    return length != 0 && length <= JOBS_ID_MAX;
}

int jobs_spec_valid(const JobSpec *job)
{
    return job != NULL && identifier(job->id) && job->priority <= JOBS_MAX_PRIORITY &&
           job->amount <= JOBS_MAX_AMOUNT &&
           (job->kind == JOB_SUM || job->kind == JOB_XOR ||
            (job->kind == JOB_FAIL && job->amount == 0));
}

static int space(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static int number(const char *text, size_t length, uint64_t *value)
{
    uint64_t result = 0;
    if (length == 0) return 0;
    for (size_t i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') return 0;
        unsigned digit = (unsigned)(text[i] - '0');
        if (result > (UINT64_MAX - digit) / 10) return 0;
        result = result * 10 + digit;
    }
    *value = result;
    return 1;
}

JobsStatus jobs_parse_spec(const char *line, JobSpec *out)
{
    if (line == NULL || out == NULL) return JOBS_INVALID;
    size_t length = 0;
    while (length <= JOBS_MAX_LINE && line[length] != '\0') ++length;
    if (length > JOBS_MAX_LINE) return JOBS_INVALID;
    const char *tokens[4];
    size_t lengths[4], position = 0;
    for (size_t i = 0; i < 4; ++i) {
        while (position < length && space(line[position])) ++position;
        size_t start = position;
        while (position < length && !space(line[position])) ++position;
        if (start == position) return JOBS_INVALID;
        tokens[i] = line + start;
        lengths[i] = position - start;
    }
    while (position < length && space(line[position])) ++position;
    if (position != length || lengths[0] > JOBS_ID_MAX) return JOBS_INVALID;
    JobSpec job = {0};
    uint64_t priority;
    if (!number(tokens[1], lengths[1], &priority) || priority > JOBS_MAX_PRIORITY ||
        !number(tokens[3], lengths[3], &job.amount)) return JOBS_INVALID;
    job.priority = (unsigned)priority;
    memcpy(job.id, tokens[0], lengths[0]);
    if (lengths[2] == 3 && memcmp(tokens[2], "SUM", 3) == 0) job.kind = JOB_SUM;
    else if (lengths[2] == 3 && memcmp(tokens[2], "XOR", 3) == 0) job.kind = JOB_XOR;
    else if (lengths[2] == 4 && memcmp(tokens[2], "FAIL", 4) == 0) job.kind = JOB_FAIL;
    else return JOBS_INVALID;
    if (!jobs_spec_valid(&job)) return JOBS_INVALID;
    *out = job;
    return JOBS_OK;
}

int job_execute(const JobSpec *job, uint64_t *value)
{
    if (!jobs_spec_valid(job) || value == NULL || job->kind == JOB_FAIL) return 1;
    uint64_t result = 0;
    for (uint64_t i = 1; i <= job->amount; ++i) {
        if (job->kind == JOB_SUM) {
            if (result > UINT64_MAX - i) return 1;
            result += i;
        } else result ^= i;
    }
    *value = result;
    return 0;
}
