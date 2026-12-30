# Verification and qualification

Weft queues remain experimental. These are regression gates, not a proof of
unbounded linearizability, lock-freedom, arbitrary capacity or production
readiness. In particular, LSCQ reclamation and segment-drain correctness are
open. Do not weaken the queue's SC reference memory orders without a documented
happens-before argument and corresponding model.

## Test layers

| Layer | Location | Purpose |
| --- | --- | --- |
| Deterministic unit | tests/unit/ | API constraints, FIFO, empty/full, exceptions, wraparound, sealing |
| Concurrent native | tests/concurrency/ | Handoff, exact-once batches, short-history linearizability, segment stress |
| Installed consumer | tests/package/ | Relocatable package, public headers and linkability |
| Model checking | genmc/ | Exhaustive RC11 exploration of finite scenarios using production queue headers |
| Negative control | genmc/controls/ | Detect a weakened message-passing assertion; verifies that checking is active |

The short-history checker enumerates legal FIFO witnesses preserving observed
real-time precedence; it is independent of any chosen linearization points.
The history has no Full case because the capacity exceeds its pushes. It
does not prove linearizability of longer histories, Full under reservations,
or LSCQ. Native model smoke tests on POSIX exercise assertions even in Release.

All bounded queue and utility tests gate Debug, Release and the sanitizer
workflows. Ordinary and ASan/UBSan runs also gate deterministic LSCQ tests.
LSCQ stress and unbounded TSan currently report separately; leak detection
is disabled only for LSCQ ASan because segment reclamation is deferred.

## GenMC

Use GenMC v0.20.0, pinned in CI to upstream commit
`fab5bba7d9efaf76990227c2f59d62c11c7ea2a3` with LLVM 19.
The CI workflow builds the tool from source and runs on PRs, development
branch pushes, main pushes, manual runs and a weekly schedule.

```sh
./genmc/run-local.sh --list
./genmc/run-local.sh queue/producer_consumer.cxx
./genmc/run-local.sh
GENMC=/path/to/genmc GENMC_TIMEOUT_SECONDS=600 ./genmc/run-local.sh
```

Each model is a standalone C++20 translation unit. The runner forces RC11,
disables automatic model selection, compiles at O1 with assertions enabled,
and runs each case with a timeout. Positive models must exit successfully
and report at least one complete execution without an error. The negative
control must report the deliberate assertion violation, not just a nonzero
exit status. A compiler failure, timeout, missing summary or unexpected
success fails the run. CI uploads per-model logs, tool version and TSV
results; locally they live under `build/genmc/logs/` (override with
`GENMC_LOG_DIR`).

| Model | Participants / capacity | Assertion |
| --- | --- | --- |
| producer_consumer | 1P/1C, 2 | Correct publication, racing Empty, no loss/duplication |
| recycle_handoff | 1P/1C, 2, prefilled | FIFO across slot recycle, successful push conserved |
| finalization | 1P/1C, 2, prefilled | Full failure seals segment; drain and attempted reopening |
| mpmc_exact_once | 2P/2C, 4 | All successful pushes delivered exactly once |
| relaxed_message_passing | 1P/1C, control | Expected RC11 failure for missing release |

Model tests must not use unbounded driver polling, randomness, clocks, or
extra synchronization that hides the queue's payload handoffs. Keep capacities
small but respect the algorithm's participant assumptions. Do not accept
zero complete executions or hide a counterexample by adding assumptions.
Retain the failing trace, source revision, tool version, configuration and
assertion when investigating a failure.

## Further qualification gates

Before production release: prove cycle/ticket uniqueness and matching-cycle
Nil unreachability; specify strict vs reservation-based Full; prove Empty,
threshold replenishment and progress; add independent bounded history models,
more wraps, payload exceptions, segment linking/draining and reclamation models.
Require negative controls for each weakened synchronization edge and run
benchmarks on x86-64 and AArch64. These are outstanding, not claimed complete.
