cmake_minimum_required(VERSION 3.25)

option(SW_BUILD_TESTS "Build unit tests" ON)
if(SW_BUILD_TESTS)
  list(APPEND VCPKG_MANIFEST_FEATURES tests)
  if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND NOT DEFINED ENV{CMAKE_TOOLCHAIN_FILE})
    find_program(VCPKG_EXECUTABLE NAMES vcpkg HINTS "$ENV{VCPKG_ROOT}")
    if(VCPKG_EXECUTABLE)
      file(REAL_PATH "${VCPKG_EXECUTABLE}" vcpkg_executable)
      get_filename_component(vcpkg_root "${vcpkg_executable}" DIRECTORY)
      set(CMAKE_TOOLCHAIN_FILE "${vcpkg_root}/scripts/buildsystems/vcpkg.cmake"
          CACHE FILEPATH "vcpkg toolchain file")
    endif()
  endif()
endif()

project(sw LANGUAGES C CXX)
include(GNUInstallDirs)

if(WIN32 AND BUILD_SHARED_LIBS)
  # Keep test executables beside the DLL, including during test discovery.
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin")
endif()

set(SW_SANITIZER "" CACHE STRING "Sanitizer: address, undefined, or thread")
set_property(CACHE SW_SANITIZER PROPERTY STRINGS "" address undefined thread)
if(NOT SW_SANITIZER STREQUAL "")
  include(cmake/Sanitizers.cmake)
endif()

add_subdirectory(src)

if(SW_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()

# Instrumented builds are for verification, not distribution.
if(NOT SW_SANITIZER)
  include(CMakePackageConfigHelpers)
  set(sw_package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/sw")
  configure_package_config_file(cmake/swConfig.cmake.in swConfig.cmake
                                INSTALL_DESTINATION "${sw_package_dir}")
  install(EXPORT swTargets NAMESPACE sw:: DESTINATION "${sw_package_dir}")
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/swConfig.cmake"
          DESTINATION "${sw_package_dir}")
endif()
