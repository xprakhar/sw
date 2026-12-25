# sw

`sw` is an early-stage C++20 concurrency library. The current focus is FIFO
queues that multiple producers and consumers can share (MPMC). The repository
contains two internal queue prototypes and tests, not a released queue API.

## Current implementation

- **Bounded SCQ (Scalable Circular Queue):** A fixed-capacity ring with
  cache-line-aware slot mapping.
  In the current prototype, a failed enqueue caused by a full queue seals it:
  queued items can still be drained, but freeing slots does not allow new
  enqueues. See [#25](https://github.com/xprakhar/sw/issues/25).
- **Unbounded LSCQ (Linked SCQ):** A queue that grows by linking SCQ segments.
  The prototype does not reclaim those segments, even on destruction. See
  [#26](https://github.com/xprakhar/sw/issues/26).

Both prototypes live in the [internal queue header](src/include/queue.hxx).
The [GoogleTest suite](tests/unit/) covers FIFO behavior, concurrent handoff,
slot reuse and rollover, and growth across segments. These tests do not
establish concurrent linearizability or production lock-free guarantees.

## Roadmap

The [GitHub project board](https://github.com/users/xprakhar/projects/2) tracks
public API contracts, portable CI and packaging, and stronger correctness and
progress verification. Planned work also includes safe memory reclamation,
specialized queues and work-stealing deques, stacks and associative containers,
and a task execution runtime. These are not shipped features.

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
build with `SW_BUILD_TESTS=OFF`. See [building and consuming sw](docs/build.md)
for installation, the CI matrix, and coverage limits.

### Sanitizers

Select `asan` (memory errors), `ubsan` (undefined behavior), or `tsan` (data
races) as the configure, build, and test preset in CMake Tools. Each preset
uses its own build directory and includes debugging symbols.

On Windows, use MSVC for `asan` and make the compiler's AddressSanitizer
runtime DLL available on `PATH` when running tests. `ubsan` and `tsan` require
a supported non-Windows toolchain, such as Clang or GCC on Linux.

## Project layout

- [`include/`](include/) - headers exposed by the build, including the cache
  slot-mapping utility and a sample greeting
- [`src/`](src/) - library sources and internal queue prototypes
- [`tests/unit/`](tests/unit/) - GoogleTest unit and concurrency tests
- [`CMakePresets.json`](CMakePresets.json) - configure, build, and test presets

See [CONTRIBUTING.md](CONTRIBUTING.md) for branch and commit conventions.
