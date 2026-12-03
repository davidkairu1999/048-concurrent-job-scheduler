# Learning guide — review and practice pending

Implementation evidence does not establish personal mastery. Documentation review, personal walkthrough and independent change remain **false/pending** until the learner actually performs them.

## New concepts

A worker pool starts a fixed number of threads and gives each one a job when available. A queue limits pending work, preventing an unlimited backlog. A mutex is a single shared key: only the holder may inspect or change the protected queue and result state. The condition variable is a notification to recheck a predicate, not a stored permission token; this is why waiting uses a loop.

Priority decides which waiting job is selected next. FIFO means first accepted, first selected among equal priorities. It does not mean a selected thread executes or finishes before every later selection. The dispatch ordinal captures the selection decision while the mutex is held. Printing copied final results in input order separates report stability from unpredictable thread timing.

Ownership means knowing who must release a resource. The pool owns copied jobs, its allocation and created threads. Joining a thread waits for it to end and transfers knowledge that it no longer accesses pool memory. A failed join cannot justify freeing that memory. Graceful shutdown closes admission while keeping accepted work available until all of it reaches a terminal result.

## Read the source in this order

1. `include/jobs.h`: identify bounds, states, status values and the opaque handle.
2. `src/job_ops.c`: trace a valid row and a decimal overflow; calculate SUM/XOR for 0, 1 and 7.
3. `src/scheduler.c`: follow init, submit, start, worker selection, terminal publication, finish and destroy.
4. `src/main.c`: follow whole-manifest validation, regular-file checks, bounded lines and final reporting.
5. `tests/gate.c` and `tests/faults.c`: explain why tests can hold actual RUNNING work without sleeps or production callbacks.
6. `tests/test_jobs.c` and `tests/test_integration.py`: locate priority/FIFO, saturation, worker limits, join retry and malformed-input evidence.

## Prediction exercises

- Before running `--demo`, rank each job's dispatch ordinal. Predict the result rows and failure summary; explain why completion order cannot be inferred.
- With two workers held inside their operations and queue capacity one, predict which of four submissions returns `JOBS_FULL`. Does rejected work consume a result slot?
- Predict finish-before-start with three accepted jobs. Contrast it with finish on an empty pool.
- Consider one low-priority running job and one newly submitted high-priority job. Which operation is preempted, and why?
- Predict the output/exit status for a duplicate ID, 129-byte line, 257th job, and `FAIL 0`.
- If worker creation fails after three successful creates and the first join fails once, list which resources remain owned and what a retry must do.

## Debugging exercises

Use an isolated branch or scratch checkout; preserve the verified implementation.

- Deliberately replace the condition-variable predicate loop with an `if`, then explain the incorrect state reachable after a spurious wakeup. Restore the code before running the official suite.
- Add a temporary debug print outside the mutex and compare its apparent order with dispatch ordinals. Explain why log order is not proof of queue-selection order.
- Break the FIFO tie comparison and find the smallest existing test that detects it.
- Remove one test wrapper's injected join failure and trace why the retained-handle test would no longer exercise its intended error path.
- Run normal, ASan, UBSan and TSan separately. Explain what each can detect and what remains unproven.

## Technical interview questions

- Why must a condition-variable wait recheck its predicate under the mutex?
- What is the linearization point for accepting a job or closing admission?
- How do queue capacity and lifetime job count differ?
- Why run operations outside the queue mutex?
- Can priority selection guarantee completion order or prevent starvation?
- How do dispatch ordinals make concurrency tests less dependent on wall-clock timing?
- Why retain a handle after a failed join? Why does destroy require external quiescence?
- What is the difference between a deliberately failed job and a failed scheduler lifecycle?
- Which ordering guarantee is available to concurrent producers?

## Reserved independent challenge — queued-job cancellation

**Unimplemented.** Add synchronized cancellation of queued jobs without cancelling running jobs. Define the queued-to-cancelled terminal transition and the race between cancellation and dequeue: once a worker has selected a job, cancellation must leave it running. Preserve exactly-once state transitions, bounded resource ownership, graceful shutdown and deterministic final reporting. Specify cancelled-job reporting and whether an undispatched cancelled job has ordinal zero before coding. Add gated tests for cancellation before dispatch, cancellation racing with dequeue or finish, repeated cancellation, and attempts against running or completed jobs. Running jobs must remain unaffected.

The learner must write the change independently, explain it and run focused checks before any learning completion flag changes.
