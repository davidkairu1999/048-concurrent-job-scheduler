# Project 048 — Concurrent Job Scheduler

## Outcome and scope

A bounded educational pthread scheduler has been implemented and locally verified. Repository: https://github.com/davidkairu1999/048-concurrent-job-scheduler. Publication SHA, matching Linux CI, clean committed macOS archive and shared portfolio/index integration are recorded by the batch release process; this local report does not infer their success. The appropriate released status is **Implemented**, never **Completed** until personal learning requirements are genuinely satisfied.

The application reads an explicitly selected synthetic manifest, validates unique IDs, priorities and closed operation choices, preloads a bounded queue, and executes with 1–8 worker threads. It supports `SUM`, `XOR`, and deliberate `FAIL`, tracks queued/running/succeeded/failed states, drains gracefully, and reports copied results in input order. Higher priority is selected first; ties preserve accepted submission order. Dispatch ordinals assigned under the mutex expose that order independently of nondeterministic parallel completion.

## Engineering decisions and invariants

The pool owns one fixed-layout allocation, copied specifications and every created worker. One mutex protects queue state and result transitions. Workers wait in predicate loops and execute operations outside the queue lock. An initial gate makes a CLI preload deterministic. Finish closes admission atomically with respect to submissions, releases the gate if needed, drains all accepted work and joins workers before release. Queue capacity and the lifetime accepted-job limit are separate bounds. No rejected submission consumes a slot.

Partial thread creation joins already created workers. A join failure retains the handle and marks successfully joined threads, allowing safe owner retry rather than freeing memory still accessible to a worker. Single-owner lifecycle control and externally protected handle lifetime are explicit API requirements; destroy requires quiescent callers. No arbitrary callback, shell command or network operation enters the production API.

## Measured evidence

- Strict normal and debug builds passed on Apple Clang 21.0.0, Darwin arm64.
- 12 named C cases passed 19,586 assertions, including 30 gated stress repetitions of 64 jobs with varying worker counts.
- 17 real executable integration methods passed using Python 3.10.11.
- Separate ASan, UBSan and TSan configurations passed the full local C and executable suites. Local TSan passed its runtime probe and full suite.
- Actual LLVM production coverage: 359/379 lines (94.72%), 345/396 branches (87.12%), 23/23 functions (100.00%).
- Clang static analysis of all three production C files exited 0 without diagnostics.
- Actual demo completed four accepted jobs with three successes and one intentional failure, preserving input-order rows and expected dispatch ordinals.

The deliberate failed job is data, not a failed scheduler lifecycle: CLI exit 0 means all accepted jobs reached terminal results and cleanup/reporting succeeded. Consumers must inspect each state and the failed count. There is no third-party C runtime dependency audit claim, no performance benchmark and no proof of all possible thread interleavings.

## Documentation and reproducibility

[README](../README.md) contains prerequisites, commands and limits. [Architecture](architecture.md) explains data flow, synchronization, ownership and error handling. [Verification](verification.md) and [JSON evidence](verification.json) contain measured checks; [demo](demo.txt) is captured output from the actual binary. [Learning guide](learning-guide.md) provides source-reading order, explanations, predictions, debugging exercises and interview questions. Build targets isolate sanitizers; Linux CI and local clean-archive verification are part of release evidence.

## Limitations and pending learning

This is a bounded local educational pool, with at most 256 accepted jobs per handle and 1,000,000 iterations per computational operation. Work is nonpreemptive; completion order is nondeterministic. There are no job retries, persistence, arbitrary callbacks, deadlines, affinity, worker resizing or real-time guarantees. Named input validation rejects leaf symlinks and nonregular files but does not claim adversarial ancestor-path protection. A selected stdin stream can wait for input.

**Reserved challenge:** synchronized cancellation of queued jobs without cancelling running jobs. This remains unimplemented. Documentation review, personal code walkthrough and an independently written change are all pending/false.

## Evidence-based draft résumé bullet

Implemented a bounded C17 pthread job scheduler with stable priority/FIFO dispatch, explicit lifecycle ownership and graceful queue draining; verified worker limits, exactly-once in-process execution and failure cleanup through 12 C cases, 17 executable tests, 30 gated stress runs and separate ASan/UBSan/TSan checks, with measured 94.72% line and 87.12% branch coverage.

This is an implementation-evidence draft, not a claim of independent authorship, personal mastery, production deployment or learner completion.
