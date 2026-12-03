# Verification evidence

Local verification on 2026-12-02 used **Apple clang version 21.0.0 (clang-2100.3.34.2)** on **Darwin arm64**, with **Python 3.10.11** for harness automation. All results below were measured from this implementation. [Machine-readable summary](verification.json) and [actual terminal demo](demo.txt) accompany this record. Root release verification adds the exact published SHA and matching Linux CI separately; no remote result is inferred from local success.

## Commands and outcomes

A clean `make clean` preceded serial `make all`, `make debug`, `make test`, `make asan`, `make ubsan`, `make tsan`, `make coverage`, and `make demo`. Every target passed. Normal and debug compile with C17, `-Wall -Wextra -Wpedantic -Werror`, and pthreads. ASan, UBSan and TSan use separate build directories/configurations. UBSan is configured to stop on undefined behavior.

| Check | Actual result |
| --- | --- |
| Normal and debug builds | PASS |
| C harness | 12 named cases; 19,586 assertions passed |
| Gated stress work | 30 seeded repetitions, 64 jobs each, varying 1/2/8 workers |
| Executable integration | 17 unittest methods passed |
| AddressSanitizer | Full C and executable suites passed |
| UndefinedBehaviorSanitizer | Full C and executable suites passed |
| ThreadSanitizer | Runtime probe and full C/executable suites passed locally |
| LLVM production line coverage | 359/379 = 94.72% |
| LLVM production branch coverage | 345/396 = 87.12% |
| LLVM production function coverage | 23/23 = 100.00% |
| Clang static analysis | All three production C files; exit 0, no diagnostics |
| Synthetic demo | Four accepted jobs; three succeeded, one deliberately failed; exit 0 |

Assertions, stress repetitions, jobs and test methods are different units; they are not summed into a misleading total test count. The 17 Python methods include their own seeded manifest repetitions and subcases. No wall-clock performance benchmark is claimed.

## What the checks exercise

The C harness covers parser boundaries and unchanged outputs on rejection; independently computed SUM/XOR results; invalid and repeated lifecycle operations; initial start gate; priority/FIFO dispatch ordinals at multiple worker counts; eight held RUNNING workers; coherent snapshots; saturation before/after start; copied submission ownership; unchanged state for rejected submissions; finish-before-start and concurrent admission closure; empty drain; total accepted-job limits; allocation failure; each thread-create failure position; failed join ownership/retry during partial init and normal finish; concurrent producers; and 30 gated stress runs with bounded live snapshot observations.

The runner gate uses test-owned synchronization, so worker-limit and queue-saturation assertions do not depend on sleeps or scheduler speed. Dispatch ordinal assertions inspect selection order independently of actual operation entry/completion timing. Exactly-once evidence counts each accepted job's entry and terminal result within the tested process; it does not claim durable or distributed exactly-once delivery.

Executable tests exercise stable input-order reports, equal-priority order, worker-count parity, operation bounds, empty manifests, read-only owned scratch files, duplicates, strict allowlisting/numeric syntax, whitespace and final newline handling, preload rejection before execution, job/line bounds, immediate rejection with a writer still holding stdin open, named directories/symlinks/FIFOs/missing files, invalid CLI configuration, help/demo and seeded workloads. All child processes have deadlines; the C harness is run through a 30-second Python subprocess timeout.

## Instrumentation scope and limits

LLVM coverage combines real instrumented C harness and application runs and excludes test source files. Production sources are `src/job_ops.c`, `src/scheduler.c` and `src/main.c`. Coverage is measured, not estimated or a target to inflate. Uncovered branches include OS synchronization/read/close/output failures and defensive cases that normal initialized pthread primitives do not produce. Test-only wrappers inject allocation/thread-creation/join failures; they do not simulate all OS failures or all possible thread schedules.

TSan is run separately from ASan/UBSan. The helper first builds/runs a synchronized pthread probe. Only the precise `FATAL: ThreadSanitizer: unexpected memory mapping` startup diagnostic, with no race warning, may be reported as an unsupported runtime. Actual race warnings, compile failures, unknown runtime failures and test failures fail the check. The current local result is **pass / full suite**, not a skip. Linux runtime support is determined by the actual CI run. Sanitizer success and static analysis are evidence for exercised paths, not proofs that no memory or concurrency defect exists.

The production runtime depends on C/POSIX/pthreads only; no third-party C vulnerability audit is fabricated. Scripts use Python standard-library modules.

## Reproduction and retained logs

Run the commands above from a fresh checkout. CI uses `ubuntu-24.04`; the release workflow also verifies a clean committed archive on supported local macOS. Build outputs are ignored. Local raw logs are retained in `build/release-evidence/{all,debug,test,asan,ubsan,tsan,coverage,demo,static-analysis}.log`. Coverage export/report are in `build/coverage/`; TSan status and complete output are in `build/tsan/result.json` and `build/tsan/output.txt`. GitHub Actions uploads Linux coverage and TSan evidence even when a step fails.

Static analysis command:

```sh
clang --analyze -std=c17 -Wall -Wextra -Wpedantic -Werror -pthread -Iinclude \
  src/main.c src/scheduler.c src/job_ops.c -Xanalyzer -analyzer-output=text
```

Documentation review, personal walkthrough and the reserved queued-job cancellation challenge remain pending; no personal learning completion is claimed.
