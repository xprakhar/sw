# Repository CI and verification infrastructure

CI uses Python 3.10+ and its standard library for repository-owned automation.
The workflows invoke Python directly; CMake, CTest, Git and GenMC remain the
underlying tools. On Windows Python imports the environment from the
Visual Studio-provided developer command before invoking CMake; no maintained
PowerShell or Bash helper is needed. Python is a development/CI dependency,
not a runtime dependency of the C++ library.

Run the tool-independent helper tests with `python3 .github/scripts/test_ci.py`.

CI is independent of the development branch name. Build and test run on pushes
to any branch, PRs and manual dispatch; only superseded PR runs are cancelled.
The installed-package smoke test uses the CMake interface of the checked-out
revision (`sw` on the legacy baseline, `weft` after the package migration).
The workflow detects that interface rather than selecting by branch name.

The portable matrix checks Linux x86-64 (GCC and Clang), Linux AArch64 (GCC)
and Windows x86-64 (MSVC). It exercises Debug and Release tests, installs
and relocates Release packages, and verifies them with the downstream consumer.
ASan, UBSan and TSan run separately. Existing non-gating stress tests retain
their separate reports; the legacy experimental-queue TSan exclusions remain
in effect on revisions where those labels are present. All other gating tests
and model-checking failures remain failures.

## Evidence

The five artifact categories are `weft-package-*`, `weft-tests-*`,
`weft-sanitizer-*`, `weft-conventions-*`, and `weft-genmc-*`.
Each upload requests 90 days of retention (subject to repository policy) and
includes SHA, run ID and attempt, plus platform/compiler/linkage or suite as
appropriate. Package candidates contain build context and compiler information
and are uploaded only after the relocated consumer succeeds. Reports preserve
JUnit, gating and non-gating logs, available configure diagnostics, and outcome
metadata where the runner reaches those steps. Cancelled or timed-out jobs may
not reach upload. No external package/OCI registry is required for development.

## GenMC

Use GenMC v0.20.0 (upstream commit
`fab5bba7d9efaf76990227c2f59d62c11c7ea2a3`), built with LLVM 19 in CI.
From Linux or WSL:

```sh
python3 genmc/run-local.py --list
python3 genmc/run-local.py --list-quick
python3 genmc/run-local.py --quick
python3 genmc/run-local.py
```

The runner discovers standalone C++ models recursively, forces RC11,
enables assertions, and retains commit, tool version, selected models,
status, output logs and any DOT counterexample graphs. A positive model must
complete at least one execution and report no error. An expected-failure
control under `genmc/controls/` must report the exact annotated assertion
violation and write a graph. Compiler errors and timeouts are failures.

The infrastructure-only baseline includes a positive release/acquire
message-passing sanity check and a deliberately relaxed negative control.
Neither verifies a production queue. Queue-specific models belong with the
corresponding implementation and are discovered automatically when present.

Non-default branch pushes and PRs without verification-sensitive changes use
the quick suite (five minutes per model); default-branch pushes, PRs changing
verification-sensitive paths, weekly scheduled runs and manual dispatch use
the full suite (30 minutes per model). Mark an extended model with
`// GenMC tier: extended` to exclude it from quick runs. Negative controls
always run. The PR check name remains `GenMC v0.20.0 / RC11`.
Bounded model checking is evidence, not an unbounded correctness proof.
