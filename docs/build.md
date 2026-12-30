# Building and consuming Invariant Weft

The repository is named `sw`; the installed CMake package is named `weft`.

The `default` preset builds the library and GoogleTest suite in
`build/default`. With tests enabled, CMake uses a supplied toolchain first,
then looks for vcpkg on `PATH` or in `VCPKG_ROOT`. To use an existing
GoogleTest installation instead of auto-selecting vcpkg, configure a fresh
build with `-DCMAKE_TOOLCHAIN_FILE=` and point `CMAKE_PREFIX_PATH` at your
dependency prefix if needed. Disable tests with `WEFT_BUILD_TESTS=OFF`.

## Install and consume

Configure and build the `package` preset, then install the result to a prefix
of your choice:

```sh
cmake --install build/package --prefix /path/to/weft-install
```

Set the downstream project's `CMAKE_PREFIX_PATH` to that prefix and link
the exported target:

```cmake
find_package(weft CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE weft::weft)
```

`weft::weft` propagates C++20 and the installed include directory. Static is the
default; set `BUILD_SHARED_LIBS=ON` to build a shared library. Use a compatible
compiler, C++ runtime, architecture and configuration for producer and
consumer. On Windows, a shared-library consumer must put the installed
`bin` directory on the DLL search path or deploy the DLL beside its executable.
The install is relocatable with the default relative install directories.
There is no versioned ABI promise and sanitizer builds are not installable
packages.

The queue implementation header under `weft/queue/detail/` is installed
for template instantiation, not a supported public API. The bounded public
queue accepts only type and capacity; the unbounded queue uses the private
finalizable implementation.

The same public headers are available in the source build and the installed
package: `<weft/greet.hxx>`, `<weft/utils/cache_remap.hxx>`,
`<weft/queue/mpmc_queue.hxx>`, and `<weft/queue/umpmc_queue.hxx>`.
`greet` writes and flushes a line to standard output, may propagate stream
exceptions, and does not promise whole-line atomicity across concurrent
callers. `CacheRemap` maps a ticket modulo the power-of-two capacity to a
slot; it is constant-time, `noexcept`, has no shared mutable state, and does
not access or own storage. Its cache-line layout requires backing storage
aligned to the line size. Where the library does not advertise
`__cpp_lib_hardware_interference_size`, it uses a 64-byte layout hint, not
a hardware detection or concurrency guarantee. Use consistent CPU tuning
across translation units sharing the layout.

## CI coverage

The [build workflow](../.github/workflows/build.yml) is the reproducible
baseline. The following entries are configured CI coverage, not release
qualification or a guarantee that a particular revision passed:

| Runner | Compiler | Coverage |
| --- | --- | --- |
| Linux x86-64 | GCC 13 | Debug/Release C++20 tests, relocated static package |
| Linux x86-64 | Clang 18 | Debug/Release C++20 tests, relocated shared package |
| Linux AArch64 (native) | GCC 13 | Debug/Release C++20 tests, relocated static package |
| Windows x86-64 | Runner's MSVC x64 toolchain (Ninja) | Debug/Release C++20 tests, relocated DLL package |
| Linux x86-64 | GCC 13 | ASan, UBSan and TSan presets |

The [standalone consumer](../tests/package/) compiles the installed headers,
links the package, checks its output, and exercises both experimental queues. CI builds the package with tests off before configuring the
consumer. The test suite covers empty/full behavior, rollover, segment growth
and concurrent handoff; it is not a linearizability or progress proof. The
experimental LSCQ concurrent producer/consumer test can stall, as observed
locally with MSVC x86-64. CI runs it with a timeout and reports it separately
as non-gating; the deterministic LSCQ growth test still gates ordinary,
ASan and UBSan runs.

Sanitizer configuration checks compiler and runtime availability by compiling
and linking; unsupported requests fail rather than building uninstrumented
code. Linux ASan disables leak detection only for LSCQ tests because
[segment reclamation is not implemented](https://github.com/xprakhar/sw/issues/26).
Address checking remains on. CI requires TSan for bounded queues and utilities; unbounded queue TSan
results are reported separately. GenMC RC11 checks gate a dedicated
workflow; see [verification](verification.md). Windows MSVC ASan is available locally with its runtime on
`PATH`; Windows UBSan/TSan, AArch64 sanitizer runs, and other OS/compiler
combinations are not covered by this CI baseline.

SCQ and LSCQ are public for development use and remain experimental, with no
stable lifetime, exception,
thread-safety or lock-free contract. No C++23/26 adapter is shipped, so
there is no supported adapter path to exercise yet. Future adapters must
probe the actual library facility before enabling it; a compiler accepting
a newer language mode is not enough. The C++20 core does not require a toolchain
upgrade for those optional features.

Use `cmake --preset release` for optimized tests; select CTest groups using
`-L bounded-queue`, `-L unbounded-queue`, or `-L non-gating`.

The portable workflow uploads relocated package candidates after the installed
consumer passes, along with JUnit and CTest logs. These are CI artifacts,
not published releases.


## CI artifacts

All workflow evidence uses GitHub Actions artifact storage with a 90-day
retention request (subject to repository policy). Names include the category,
platform/toolchain or suite, tested SHA, run ID and attempt. Each report bundle
contains context and job outcome metadata where the runner reaches those steps.
Package candidates are uploaded only after the relocated consumer passes.
Each candidate includes `BUILD-INFO.json` and `COMPILER.txt` from the same run.
Test and sanitizer bundles retain separate gating and non-gating CTest logs
and JUnit reports, plus available CMake configure diagnostics. Failure evidence
is uploaded even after a test or build failure when a runner is available.
Cancelled or timed-out jobs may not reach upload. No container registry or
external artifact server is necessary. Benchmark, coverage and static-analysis artifact categories are produced by the
[quality workflow](ci.md#quality-analysis-and-performance-baseline).

Push workflows verify each delivered push head on any branch;
a push containing multiple commits is not a separate run per intermediate
commit. New pushes do not cancel older push runs. Superseded PR runs may be
cancelled intentionally.
