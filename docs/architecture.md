# Architecture

## Data and ownership

`Jobs` contains an opaque implementation pointer. `jobs_init` uses one zeroed allocation for a mutex, condition variable, eight thread slots and join flags, a 256-entry queue of indices, and 256 owned `JobResult` records. The queue's configured bound is independent of the lifetime accepted count. Result slots never move or get reused during a handle's lifetime. No allocations occur when submitting or executing jobs. pthread runtime stacks/resources are managed by the OS and are separate from the application's one pool allocation.

`JobSpec` owns a fixed ID array, priority, enum operation and bounded amount. Submission copies it, so the caller may reuse its input immediately after return. Snapshots copy records while holding the mutex; insufficient output capacity returns `JOBS_LIMIT` without changing caller output/count. A final snapshot contains all accepted records in submission order. The CLI preloads jobs in manifest order.

```mermaid
flowchart LR
  M[Validated synthetic manifest] --> S[Submit copied specs]
  S --> Q[Bounded queue of result indices]
  Q --> L[Mutex: priority / FIFO selection and ordinal]
  L --> W[1 to 8 workers]
  W --> O[Allowlisted SUM / XOR / FAIL]
  O --> R[Mutex: publish terminal result]
  R --> F[Finish joins all workers]
  F --> P[Print results in input order]
```

## Synchronization invariants

One mutex protects queue contents/count, result state, start/closing flags and dispatch ordinal assignment. Workers wait in a predicate loop, tolerating spurious wakeups. The initial start gate allows deterministic preload selection. Under the mutex, selection scans queued indices for maximum priority; ties select the earliest accepted index. Selection removes exactly one index, changes `QUEUED` to `RUNNING`, and assigns the next ordinal. An operation runs outside the mutex, permitting parallel work; the worker then publishes value/error and one terminal state under the mutex. No accepted index is enqueued twice.

At any moment, queued + running + succeeded + failed equals total accepted. Running is at most the created worker count. Ordinals are unique and contiguous among dispatched jobs. Failed operation results have value 0 and error 1. `FAIL` is an ordinary terminal outcome and does not halt other jobs. Running jobs are never preempted for a later higher-priority submission; priority applies only at each queue selection. Continuous higher-priority traffic can delay lower priority work, though total admission is bounded.

Submit and finish linearize admission under the same mutex: a submission either enters before closure and is drained, or receives `JOBS_CLOSED`. Finish sets both started and closing, broadcasts, and joins without holding the queue mutex. Workers exit only when closing and the queue is empty. Successful finish checks all accepted records are terminal; it cannot silently report success with dropped jobs.

The lifecycle owner alone controls start/finish/destroy and the join bookkeeping. Concurrent submit/snapshot are supported only while the handle's lifetime is externally protected. Destroy requires external quiescence of API callers. Thread cancellation and caller interruption during lifecycle operations are unsupported. `pthread_join` completion establishes that result writers have stopped before final validation or freeing pool memory.

## Failure behavior

Invalid submissions, duplicates, full queues and lifetime limits leave scheduler state unchanged. Allocation failure leaves a zero handle. If creating worker N fails, initialization releases already created workers and joins them. A join failure marks only the successfully joined threads, retains the allocation and handle, and permits a later lifecycle-owner retry. This also applies to failed initialization; callers must inspect/release a retained handle. No state is freed until every owned thread has successfully joined. An unexpected synchronization error produces `JOBS_THREAD_ERROR`; correct initialized-object use is the supported contract, not recovery from corrupted pthread primitives.

The CLI validates the complete bounded manifest before initialization. It closes named inputs and destroys the pool on error paths, retries retained cleanup once, and reports failure rather than publishing a success summary. Persistent OS join failures leave resources to process teardown; the reusable API retains ownership so its caller can retry. Named inputs are opened nonblocking/no-follow and checked with `fstat` before `fdopen`, preventing FIFO blocking and leaf-symlink traversal. Ancestor path components are caller-owned and not comprehensively resolved by this reader. Input files are read only; a concurrent writer can change contents and is outside the single-operator synthetic-input model.

## Bounds and arithmetic

| Resource | Bound |
| --- | --- |
| Workers | 1–8 |
| Queued jobs | Configurable 1–256 |
| Total accepted jobs | 256 per handle |
| Manifest lines | 512, including blank lines |
| Bytes per line | 128, excluding newline |
| ID | 1–16 permitted ASCII characters |
| Priority | 0–9, higher first |
| SUM/XOR amount | 0–1,000,000 |

Parsing checks decimal overflow before multiplication/addition and commits only valid specs. SUM has a checked addition even though the maximum result 500,000,500,000 fits `uint64_t`; XOR also returns `uint64_t`. Queue indices and ordinals are bounded by 256. Linear scans and queue shifts cost O(queued jobs), deliberately simple at this scale. Job execution is O(amount), with at most 256 million iterations per full manifest; there are no wall-clock performance claims.

## Test seams and limitations

Production accepts only enum-selected operations. Unit builds rewrite the scheduler's internal `job_execute` reference to a test wrapper that gates active workers with its own mutex/condition variable, then calls the real operation. Separate test-only allocation and pthread wrappers inject failures and count owned/joined threads. None of these hooks exist in the production public API or binary.

There is no cancellation, work stealing, timed waits, affinity, dynamic worker resizing, arbitrary callback registration, persistence, external execution or starvation-freedom guarantee. Dispatch order is deterministic for a fixed already-queued set; concurrent submission acceptance order and thread completion timing depend on scheduling. This scheduler is for education, not a production service or hard-real-time workload.
