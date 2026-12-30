cmake_minimum_required(VERSION 3.25)
project(weft_benchmarks LANGUAGES CXX)

# Consume the relocated library package; do not introduce a library dependency.
find_package(weft CONFIG QUIET)
if(TARGET weft::weft)
  set(weft_benchmark_library weft::weft)
else()
  find_package(sw CONFIG REQUIRED)
  set(weft_benchmark_library sw::sw)
endif()
find_package(benchmark CONFIG REQUIRED)

file(GLOB_RECURSE benchmark_sources CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/*.cxx")
# Do not accidentally pick up generated compiler probes in an in-source build.
list(FILTER benchmark_sources EXCLUDE REGEX "/CMakeFiles/")
if(NOT benchmark_sources)
  message(FATAL_ERROR "No benchmark sources found")
endif()

add_executable(weft_benchmarks ${benchmark_sources})
target_compile_features(weft_benchmarks PRIVATE cxx_std_20)
target_link_libraries(weft_benchmarks PRIVATE
  ${weft_benchmark_library} benchmark::benchmark_main)
