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

The seven artifact categories are `weft-package-*`, `weft-tests-*`,
`weft-sanitizer-*`, `weft-genmc-*`, `weft-analysis-*`, `weft-coverage-*`,
and `weft-benchmark-*`.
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

## Quality analysis and performance baseline

The Quality and benchmarks workflow runs on Linux x86-64 with the same
Clang/LLVM 18 toolchain used by the portable matrix. It runs on branch
pushes and PRs, with a weekly schedule and manual dispatch for repeatable
measurements. Python only invokes established tools; the library remains
free of their runtime dependencies.

- **Clang-Format:** repository style in `.clang-format` (LLVM, two-space
  indentation, 80 columns). The baseline records a patch and the files
  that differ; it does not mass-reformat existing implementation code.
- **Clang-Tidy:** use the actual CMake compilation database and focused
  analyzer, bug-prone, performance and portability checks. Export compiler
  diagnostics and per-translation-unit fixes without modifying sources.
  Diagnostics are initially advisory; compilation or tool failures fail.
- **LLVM source-based coverage:** compile with Clang coverage instrumentation,
  run the normal gating CTest selection, combine raw profiles with
  `llvm-profdata`, and report covered production source lines and branches
  as text, JSON summary and LCOV. Tests, model drivers, benchmarks and
  toolchain headers are excluded. Coverage measures executed regions,
  not memory-model correctness or concurrency schedule coverage.
- **Google Benchmark:** use the installed CMake package, not an internal
  source include path. The standalone benchmark target discovers `.cxx`
  sources recursively. The initial cases exercise cache remapping at two
  ring capacities. Add queue-specific benchmarks beside the qualified
  queue implementation. Shared-runner runs use short repeated measurements;
  scheduled/manual runs sample longer. JSON includes runtime context.
  There is no latency or throughput gate without a reproducible,
  controlled baseline on dedicated hardware.

Run a quality task locally on Ubuntu/WSL (with the documented toolchain
packages already installed, omit `--skip-install` to install via apt):

```sh
python3 .github/scripts/quality.py static --skip-install
python3 .github/scripts/quality.py coverage --skip-install
python3 .github/scripts/quality.py benchmark --skip-install
python3 .github/scripts/test_quality.py
```

The first report establishes an auditable baseline; style cleanup and static
analysis findings must be triaged before turning advisory diagnostics into
required gates. Set a coverage target only after the initial coverage report
and the intended correctness requirements are reviewed. Do not compare
shared-runner timing as if it were a stable performance regression gate.

Tool references: [Clang-Format](https://clang.llvm.org/docs/ClangFormat.html),
[Clang-Tidy](https://clang.llvm.org/extra/clang-tidy/),
[LLVM source-based coverage](https://releases.llvm.org/18.1.7/tools/clang/docs/SourceBasedCodeCoverage.html),
[Google Benchmark](https://google.github.io/benchmark/user_guide.html).
