# 048 — Concurrent Job Scheduler

A bounded C17 worker pool for synthetic `SUM`, `XOR`, and deliberately failing `FAIL` jobs. It uses pthreads, a priority queue protected by one mutex, condition-variable waits, and graceful draining. Results are printed in input order; a dispatch ordinal records the exact selection order independently of thread timing.

## Build and run

Requires Clang, Make, POSIX pthreads, and Python 3 for test automation. The C application has no third-party runtime dependencies. Supported targets are local macOS and Ubuntu Linux CI; no global installs are required when those tools are present.

```sh
make all
make demo
jobs_scratch=$(mktemp -d)
printf 'first 1 SUM 10\nsecond 9 XOR 7\nfailed 5 FAIL 0\n' > "$jobs_scratch/jobs.txt"
build/job-scheduler "$jobs_scratch/jobs.txt" 2 8
printf 'only 3 SUM 5\n' | build/job-scheduler - 1 4
make debug
make test
make asan
make ubsan
make tsan
make coverage
```

Use an explicitly selected, owned synthetic manifest. For your own example, create a fresh file in an owned scratch directory; the program only reads it. `--help` explains the CLI. Standard input (`-`) can wait for input; tests impose subprocess deadlines.

## Input and output contract

`job-scheduler FILE WORKERS CAPACITY` accepts 1–8 workers and queue capacity 1–256. Each nonblank line has exactly four space/tab/CR-separated fields: `ID PRIORITY OP AMOUNT`. IDs contain 1–16 ASCII letters, digits, underscores or hyphens and must be unique. Priority is 0–9, with higher values selected first. Equal priorities use accepted submission order. Decimal values have no sign; `SUM` and `XOR` accept amount 0–1,000,000. `SUM n` adds integers 1 through n; `XOR n` bitwise-XORs them. Zero gives zero. `FAIL 0` produces a failed job with error 1 and value 0.

The manifest has at most 256 jobs, 512 lines including blanks, and 128 bytes per line excluding newline. Empty manifests are valid. CRLF and a final line without newline are accepted. NUL, other control bytes, non-ASCII input, comments, extra fields and unknown operations are rejected. Overlong or invalid lines are rejected immediately. Named inputs must open as regular files; leaf symlinks, directories and FIFOs are rejected. Ancestor symlinks are not prevented: callers select owned paths, and concurrent path replacement is outside the supported input model.

The CLI validates the entire manifest and queue capacity before starting workers. Capacity must hold the entire CLI preload; a full preload is rejected before any job executes. The reusable API additionally permits concurrent dynamic submission: `JOBS_FULL` means no job was accepted, and a caller may retry later. Its total accepted-job limit is 256 for the handle's entire lifetime, including finished jobs.

Output contains a `SCHEDULER` header, one `JOB` row per input job, and a `SUMMARY`. Dispatch ordinals are one-based, assigned under the queue mutex. They describe selection, not start/completion timestamps. Completion order is unconstrained. Exit 0 means every accepted job reached a terminal state and cleanup succeeded, including intentional `FAIL` jobs; exit 2 is invalid input/configuration; exit 1 is an operational, limit or queue-full failure. Partial output is possible if stdout fails after work completes.

## Ownership and lifecycle

Zero-initialize a `Jobs` handle. `jobs_init` owns one allocation and up to eight threads, initially waiting behind the start gate. Submit copies job specifications. `jobs_start` releases the gate; `jobs_finish` closes admission, starts if necessary, drains accepted work and joins every owned thread. Repeating a successful start or finish is safe within its lifecycle phase. `jobs_destroy` drains if needed and releases resources. Results and snapshots are copies, retained in acceptance order.

A single owner must serialize start, finish and destroy. Submit and snapshot may run concurrently while the handle lifetime is externally protected; destroy requires all other API callers to be quiescent. Do not copy a live handle or externally cancel its threads. If a join fails, the handle remains owned and must be retried with finish/destroy; even a failed initialization can retain a nonempty handle after a cleanup join failure. There is no cancellation API.

## Evidence and learning

[Architecture](docs/architecture.md), [verification](docs/verification.md), [captured demo](docs/demo.txt), [learning guide](docs/learning-guide.md), and [project report](docs/project-report.md) explain the implementation and measured checks. TSan uses a runtime probe and distinguishes one precise unsupported-runtime diagnostic from actual race failures. Sanitizers cover exercised paths, not a proof of all possible schedules.

This is an educational local worker pool with bounded built-in jobs. There are no arbitrary callbacks, shell commands, network jobs, persistence, job retries, deadlines, real-time guarantees, preemption or cancellation. Personal review, walkthrough and independent practice remain pending. The reserved queued-job cancellation challenge is intentionally unimplemented.
