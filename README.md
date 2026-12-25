# sw

`sw` is a C++ concurrent data structures library designed for high-performance
multithreaded applications.

## Goals

The library aims to provide:

- Lock-free queues:
  - SPSC
  - MPMC
  - SPMC
  - MPSC
- Safe memory reclamation
- Work-stealing deques
- Concurrent stacks
- Additional concurrent data structures and synchronization primitives

The exact API and implementation details may evolve as the library grows.

## Requirements

- A C++ compiler with C++ standard library support
- CMake 4.5 or newer
- Ninja
- `vcpkg` available on `PATH`

The project uses the vcpkg manifest in `vcpkg.json` to install its dependencies.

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

To configure a build without tests:

```sh
cmake --preset default -DSW_BUILD_TESTS=OFF
cmake --build --preset default
```

### Sanitizers

Select `asan` (memory errors), `ubsan` (undefined behavior), or `tsan` (data
races) as the configure, build, and test preset in CMake Tools. Each preset
uses its own build directory and includes debugging symbols.

On Windows, use MSVC for `asan` and make the compiler's AddressSanitizer
runtime DLL available on `PATH` when running tests. `ubsan` and `tsan` require
a supported non-Windows toolchain, such as Clang or GCC on Linux.

## Project layout

- `include/` - public headers
- `src/` - library sources and private headers
- `tests/unit/` - GoogleTest unit tests
- `CMakeLists.txt` - top-level CMake configuration
- `CMakePresets.json` - configure, build, and test presets
- `vcpkg.json` - vcpkg dependencies
- `vcpkg-configuration.json` - vcpkg registry configuration
