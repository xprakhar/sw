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
The CI workflow builds the tool from source and selects a suite by event and
the changes in the tested PR merge commit:

| Suite | CI events | Models | Timeout per model |
| --- | --- | --- | --- |
| Quick | PRs without verification-sensitive changes; non-default branch pushes | Unmarked models and all negative controls | 5 minutes |
| Full | PRs with verification-sensitive changes; default branch pushes; weekly schedule on the default branch; manual dispatch | All models, including extended cases | 30 minutes |

Verification-sensitive changes include production sources and headers,
GenMC models and runner code, CMake configuration and test registration, the
GenMC workflow, CI scripts, and `.gitattributes`. Deletions and moves into or out of these
paths also select the full suite. If the diff cannot be determined, CI runs
the full suite.

Both PR suites report the same check, **GenMC v0.20.0 / RC11**. Require that
check in branch protection or a ruleset to block merging on failure or
timeout. Push runs use the **(push)** suffix, and scheduled and manual runs
use **(full)**, so neither can satisfy the required PR check.

To move a slow model out of the quick suite, add the exact line
`// GenMC tier: extended` to its source. New models are quick by default. The
marker follows the file when it moves or is renamed and does not change
whether it runs as a native smoke test.

```sh
python3 genmc/run-local.py --list
python3 genmc/run-local.py --list-quick
python3 genmc/run-local.py --quick
python3 genmc/run-local.py queue/producer_consumer.cxx
python3 genmc/run-local.py
GENMC_TIMEOUT_SECONDS=1800 python3 genmc/run-local.py queue/mpmc_exact_once.cxx
```

Discovery scans `genmc/` recursively for standalone `.cxx` models. Add, move,
rename, or delete a model without editing a manifest; use `--list` to preview
the discovered paths without installing GenMC. POSIX native smoke tests also
discover positive models and exclude the top-level `controls/` subtree.

The runner forces RC11, disables automatic model selection, compiles at O1
with assertions enabled, and runs each case with a timeout. Positive models
must exit successfully and report at least one complete execution without an
error. Each model under `controls/` must declare its intended assertion in a
`// GenMC expected assertion: <expression>` comment. The exact assertion
violation and a counterexample graph are required for the control to pass.
Compiler errors, timeouts, missing summaries for positive models, and
unexpected control successes fail the run.

Each invocation uses a fresh `run-<short-commit>-<id>` directory under
`build/genmc/logs/` (override the parent with `GENMC_LOG_DIR`). It contains the
full commit SHA and working-tree status in `revision.txt`, the tool version,
the selected model list, and `results.tsv`. Each model gets an `output.log`
and, if GenMC emits a graph for an error or warning, `execution.dot`. The TSV
lists the graph path relative to the run directory, or shows `-` if none was
produced (for example, on a compiler error). Graphviz can render it with
`dot -Tsvg execution.dot -o execution.svg`. CI uploads the evidence even after
a failed verification step, in `weft-genmc-rc11-<suite>-<full-commit>-<run-id>-<attempt>` (the tested
merge commit for PR runs). A timeout fails either suite but does not prove a
bug. Any diagnostic graph GenMC already wrote is retained.

Use the quick suite for unrelated changes, not to bypass a timeout in a
required full run. The bounded models complement native and sanitizer tests.

| Model | Participants / capacity | Assertion |
| --- | --- | --- |
| producer_consumer | 1P/1C, 2 | Correct publication, racing Empty, no loss/duplication |
| recycle_handoff | 1P/1C, 2, prefilled | FIFO across slot recycle, successful push conserved |
| finalization | 1P/1C, 2, prefilled | Full failure seals segment; drain and attempted reopening |
| mpmc_exact_once (extended) | 2P/2C, 4 | All successful pushes delivered exactly once |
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

CI uses a 90-day retention request; evidence also includes workflow context,
suite configuration, tool versions where available, and job outcome metadata.
See [CI artifacts](build.md#ci-artifacts) for retention and cancellation limits.
