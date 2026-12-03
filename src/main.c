#define _POSIX_C_SOURCE 200809L
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#endif
#include "jobs.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_MANIFEST_LINES 512U

static const char *status_name(JobsStatus status)
{
    switch (status) {
    case JOBS_OK: return "OK";
    case JOBS_INVALID: return "INVALID";
    case JOBS_FULL: return "FULL";
    case JOBS_LIMIT: return "LIMIT";
    case JOBS_CLOSED: return "CLOSED";
    case JOBS_NO_MEMORY: return "NO_MEMORY";
    case JOBS_THREAD_ERROR: return "THREAD_ERROR";
    }
    return "INVALID";
}

static int report(JobsStatus status)
{
    fprintf(stderr, "ERROR\t%s\n", status_name(status));
    return status == JOBS_INVALID ? 2 : 1;
}

static int run(const JobSpec *specs, size_t count, size_t workers, size_t capacity)
{
    if (count > capacity) return report(JOBS_FULL);
    Jobs jobs = {0};
    JobsStatus status = jobs_init(&jobs, workers, capacity);
    for (size_t i = 0; status == JOBS_OK && i < count; ++i)
        status = jobs_submit(&jobs, &specs[i]);
    if (status == JOBS_OK) status = jobs_start(&jobs);
    if (status == JOBS_OK) status = jobs_finish(&jobs);
    JobResult results[JOBS_MAX_JOBS];
    size_t obtained = 0;
    if (status == JOBS_OK) status = jobs_snapshot(&jobs, results, JOBS_MAX_JOBS, &obtained);
    JobsStatus cleanup = jobs_destroy(&jobs);
    if (status == JOBS_OK) status = cleanup;
    if (status != JOBS_OK) {
        /* A failed join retains the handle; retry before process exit. */
        if (jobs.impl != NULL) (void)jobs_destroy(&jobs);
        return report(status);
    }
    printf("SCHEDULER\tworkers=%zu\tcapacity=%zu\n", workers, capacity);
    size_t succeeded = 0, failed = 0;
    for (size_t i = 0; i < obtained; ++i) {
        const JobResult *result = &results[i];
        const char *operation = result->spec.kind == JOB_SUM ? "SUM" :
                                result->spec.kind == JOB_XOR ? "XOR" : "FAIL";
        if (result->state == JOB_SUCCEEDED) ++succeeded;
        else ++failed;
        printf("JOB\t%s\tpriority=%u\top=%s\tstate=%s\tvalue=%" PRIu64
               "\tdispatch=%zu\terror=%d\n", result->spec.id, result->spec.priority,
               operation, result->state == JOB_SUCCEEDED ? "SUCCEEDED" : "FAILED",
               result->value, result->dispatch_ordinal, result->error);
    }
    printf("SUMMARY\taccepted=%zu\tsucceeded=%zu\tfailed=%zu\n", obtained, succeeded, failed);
    if (fflush(stdout) != 0) { perror("output"); return 1; }
    return 0;
}

static int configuration(const char *text, size_t maximum, size_t *out)
{
    size_t value = 0, length = 0;
    while (text[length] != '\0') {
        char c = text[length++];
        if (length > 3 || c < '0' || c > '9') return 0;
        value = value * 10 + (size_t)(c - '0');
    }
    if (value == 0 || value > maximum) return 0;
    *out = value;
    return 1;
}

/* 0 EOF, 1 complete line, 2 invalid line, -1 read failure. */
static int read_line(FILE *input, char *line)
{
    size_t used = 0;
    int any = 0;
    for (;;) {
        int c = fgetc(input);
        if (c == EOF) {
            if (ferror(input)) return -1;
            if (!any) return 0;
            break;
        }
        any = 1;
        if (c == '\n') break;
        if ((c < 32 && c != '\t' && c != '\r') || c > 126 || used == JOBS_MAX_LINE) {
            line[used] = '\0';
            return 2;
        }
        line[used++] = (char)c;
    }
    line[used] = '\0';
    return 1;
}

static FILE *open_manifest(const char *path, int *owned)
{
    *owned = 0;
    if (strcmp(path, "-") == 0) return stdin;
    int descriptor = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
    if (descriptor < 0) return NULL;
    struct stat metadata;
    int checked = fstat(descriptor, &metadata);
    if (checked != 0 || !S_ISREG(metadata.st_mode)) {
        int saved = checked != 0 ? errno : EINVAL;
        (void)close(descriptor);
        errno = saved;
        return NULL;
    }
    FILE *input = fdopen(descriptor, "r");
    if (input == NULL) {
        int saved = errno;
        (void)close(descriptor);
        errno = saved;
    } else *owned = 1;
    return input;
}

static int blank(const char *line)
{
    for (; *line != '\0'; ++line)
        if (*line != ' ' && *line != '\t' && *line != '\r') return 0;
    return 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        return puts("usage: job-scheduler FILE WORKERS CAPACITY\n"
                    "       job-scheduler --demo | --help\n"
                    "Manifest: ID PRIORITY SUM|XOR|FAIL AMOUNT. FILE - reads stdin.\n"
                    "Workers 1..8; queue capacity 1..256; priority 0..9 (higher first).\n"
                    "Only bounded built-in synthetic jobs; no external execution.") == EOF ? 1 : 0;
    }
    if (argc == 2 && strcmp(argv[1], "--demo") == 0) {
        const JobSpec specs[] = {{"low", 1, JOB_SUM, 10}, {"high", 9, JOB_XOR, 7},
                                 {"fail", 5, JOB_FAIL, 0}, {"fifo", 9, JOB_SUM, 5}};
        return run(specs, 4, 2, 4);
    }
    size_t workers, capacity;
    if (argc != 4 || !configuration(argv[2], JOBS_MAX_WORKERS, &workers) ||
        !configuration(argv[3], JOBS_MAX_QUEUE, &capacity)) {
        fputs("usage: job-scheduler FILE WORKERS CAPACITY | --demo | --help\n", stderr);
        return 2;
    }
    int owned;
    FILE *input = open_manifest(argv[1], &owned);
    if (input == NULL) { perror("manifest"); return 1; }
    JobSpec specs[JOBS_MAX_JOBS];
    size_t count = 0;
    unsigned lines = 0;
    int status = 0;
    for (;;) {
        char line[JOBS_MAX_LINE + 1];
        int read_status = read_line(input, line);
        if (read_status == 0) break;
        if (read_status < 0) { perror("read manifest"); status = 1; break; }
        if (++lines > MAX_MANIFEST_LINES) { status = report(JOBS_LIMIT); break; }
        if (read_status == 2) { status = report(JOBS_INVALID); break; }
        if (blank(line)) continue;
        if (count == JOBS_MAX_JOBS) { status = report(JOBS_LIMIT); break; }
        JobsStatus parsed = jobs_parse_spec(line, &specs[count]);
        if (parsed != JOBS_OK) { status = report(parsed); break; }
        for (size_t i = 0; i < count; ++i)
            if (strcmp(specs[i].id, specs[count].id) == 0) status = report(JOBS_INVALID);
        if (status != 0) break;
        ++count;
    }
    if (owned && fclose(input) != 0) { perror("close manifest"); status = 1; }
    if (status == 0) status = run(specs, count, workers, capacity);
    return status;
}
