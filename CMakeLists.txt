cmake_minimum_required(VERSION 4.5)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  find_program(VCPKG_EXECUTABLE NAMES vcpkg REQUIRED)
  file(REAL_PATH "${VCPKG_EXECUTABLE}" VCPKG_EXECUTABLE_REAL)
  get_filename_component(VCPKG_ROOT "${VCPKG_EXECUTABLE_REAL}" DIRECTORY)
  set(
    CMAKE_TOOLCHAIN_FILE
    "${VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake"
    CACHE FILEPATH "Vcpkg toolchain file"
  )
endif()

project(sw LANGUAGES C CXX)

set(SW_SANITIZER "" CACHE STRING "Sanitizer: address, undefined, or thread")
set_property(CACHE SW_SANITIZER PROPERTY STRINGS "" address undefined thread)
if(NOT SW_SANITIZER STREQUAL "")
  include(cmake/Sanitizers.cmake)
endif()

add_subdirectory(src)

option(SW_BUILD_TESTS "Build Unit tests" ON)
if(SW_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
