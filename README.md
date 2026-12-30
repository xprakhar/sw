# Invariant Weft

**C++ concurrency and asynchronous execution, from atomics to I/O.**

Weft is an early-stage, modular C++20 library being developed for concurrent
data structures, safe memory reclamation, CPU executors, coroutines, and
asynchronous socket and file I/O. It is intended as a reusable foundation for
concurrent services, storage systems, and protocol runtimes.

The `sw` repository hosts Invariant Weft and builds the `weft` CMake package.
Today the library contains experimental FIFO queue prototypes and build/test
infrastructure, not a released concurrency or async-I/O API.

## Current implementation

- **Bounded SCQ (Scalable Circular Queue):** A fixed-capacity ring with
  cache-line-aware slot mapping.
  The standalone queue can reuse freed slots. The finalizable variant used for
  linked segments seals on a failed enqueue when full; sealed segments can
  still be drained. See [#25](https://github.com/xprakhar/sw/issues/25).
- **Unbounded LSCQ (Linked SCQ):** A queue that grows by linking SCQ segments.
  The prototype does not reclaim those segments, even on destruction. See
  [#26](https://github.com/xprakhar/sw/issues/26).

The bounded public API is `weft::mpmc_queue<T, Size>`; finalizable segment
implementation is internal under `weft::detail`. The experimental public queue headers are the [MPMC queue](include/weft/queue/mpmc_queue.hxx)
and the [unbounded MPMC queue](include/weft/queue/umpmc_queue.hxx).
The [GoogleTest suite](tests/) covers FIFO behavior, concurrent handoff,
slot reuse and rollover, and growth across segments. These tests do not
establish concurrent linearizability or production lock-free guarantees.

## Build and verification baseline

See [repository CI and verification infrastructure](docs/ci.md) for workflows,
artifacts, and reusable GenMC controls.

The relocatable CMake package, downstream-consumer smoke test, native
Linux x86-64/AArch64 and Windows x86-64 CI, and ASan/UBSan/TSan presets are
in place. See [build and coverage details](docs/build.md) and [the baseline
CI issue](https://github.com/xprakhar/sw/issues/10).
The sample greeting, cache-remapping utility, and experimental queues are installed. The
experimental queue tests have documented non-gating cases and LSCQ leak
checking is disabled where applicable because reclamation is incomplete.

## Intended capabilities

These are roadmap targets, not shipped functionality.

| Workstream | Planned capabilities |
| --- | --- |
| Concurrent structures | Bounded/unbounded queues, SPSC, MPSC, work stealing, stacks, maps and ordered structures |
| Safe memory reclamation | Hazard Pointers, Hazard Eras, EBR/QSBR; optional RCU and qualified advanced reclamation |
| CPU execution | Fixed-worker and work-stealing executors, task groups, channels, timers and cooperative cancellation |
| Coroutines | C++20 tasks, awaitables and structured lifetime; optional C++26 scheduler/sender/receiver interoperability |
| Asynchronous I/O | Linux `epoll` readiness-based sockets and `io_uring` completion-based socket and file operations, with backpressure and explicit cancellation |

The [GitHub project board](https://github.com/users/xprakhar/projects/2) and
[issues](https://github.com/xprakhar/sw/issues) track progress, including
[public contracts](https://github.com/xprakhar/sw/issues/62),
[verification](https://github.com/xprakhar/sw/issues/12), and the unified
[execution/async-I/O epic](https://github.com/xprakhar/sw/issues/8).
Progress claims are operation-specific and depend on stated hardware,
allocator, payload and reclamation assumptions; coroutine suspension and
asynchronous I/O do not inherently guarantee lock-free execution.

## Requirements

- A C/C++ toolchain with C++20 support
- CMake 3.25 or newer
- Ninja for the supplied presets (other CMake generators also work)

The library itself has no third-party dependency. Tests require GoogleTest;
use an installed package or let vcpkg install the [manifest's](vcpkg.json)
`tests` feature.

## Build

From the repository root:

```sh
cmake --preset default
cmake --build --preset default
```

The default preset uses Ninja, creates a Debug build in `build/default`, and
enables compile-command export.

To force a clean reconfiguration:

```sh
cmake --fresh --preset default
cmake --build --preset default
```

## Test

Tests are enabled by default. Run them with:

```sh
ctest --preset default
```

For a build without tests, use the `package` preset or configure a fresh
build with `WEFT_BUILD_TESTS=OFF`. See [building and consuming Weft](docs/build.md)
for installation, the CI matrix, and coverage limits. The package is named
`weft` and exports the `weft::weft` target.

### Sanitizers

Select `asan` (memory errors), `ubsan` (undefined behavior), or `tsan` (data
races) as the configure, build, and test preset in CMake Tools. Each preset
uses its own build directory and includes debugging symbols.

On Windows, use MSVC for `asan` and make the compiler's AddressSanitizer
runtime DLL available on `PATH` when running tests. `ubsan` and `tsan` require
a supported non-Windows toolchain, such as Clang or GCC on Linux.

### GenMC (local)

On Linux or WSL, use the [runner](genmc/run-local.py) to run the RC11 model
checks, list them, or select a single test by its path relative to `genmc/`:

```sh
python3 genmc/run-local.py
python3 genmc/run-local.py --list
python3 genmc/run-local.py --quick
python3 genmc/run-local.py --list-quick
python3 genmc/run-local.py queue/producer_consumer.cxx
```

Add each new test as a standalone `.cxx` file with its own `main()` under
`genmc/`, grouped by component (such as `queue/`). Keep shared helpers in
headers. The runner discovers tests recursively, runs each separately, and
returns a nonzero status if any test fails. No registration is needed when a
model is added, moved, renamed, or deleted.

The runner targets GenMC v0.20.0 and does not require a Weft CMake build. It uses `genmc` from `PATH` or falls back to a sibling GenMC source
build at `../genmc/RelWithDebInfo/bin/genmc`. Set `GENMC=/path/to/genmc` to
override either location. Positive models also run as native smoke tests on POSIX. The dedicated CI
verification workflow builds pinned GenMC and runs the full suite on PRs
that change production code, models, or verification tooling. Other PRs and
non-default branch pushes run the quick suite. Default-branch pushes,
manual dispatches and the weekly schedule run the full suite. Mark a slow model with
`// GenMC tier: extended` to exclude it from the quick suite. Both suites upload
commit- and run-tagged logs and DOT graphs for reported counterexamples, with a 90-day retention request. See
[verification](docs/verification.md) for the evidence layout and coverage.

## Project layout

- [`include/`](include/) - public headers, including the experimental queues,
  cache slot-mapping utility, and sample greeting
- [`src/`](src/) - library sources
- [`tests/unit/`](tests/unit/) - deterministic GoogleTest cases
- [`tests/concurrency/`](tests/concurrency/) - native concurrent histories and stress
- [`tests/package/`](tests/package/) - standalone installed-package consumer
- [`genmc/`](genmc/) - local GenMC runner and model-checking tests
- [`CMakePresets.json`](CMakePresets.json) - configure, build, and test presets

See [CONTRIBUTING.md](CONTRIBUTING.md) for branch and commit conventions.
