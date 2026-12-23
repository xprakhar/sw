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

option(SW_BUILD_TESTS "Build Unit tests" ON)

if (SW_BUILD_TESTS)
  enable_testing()
endif()

add_subdirectory(src)
add_subdirectory(tests)