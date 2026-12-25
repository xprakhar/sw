cmake_minimum_required(VERSION 3.25)
project(sw_package_smoke LANGUAGES CXX)

find_package(sw CONFIG REQUIRED)
add_executable(sw_package_smoke main.cxx)
target_link_libraries(sw_package_smoke PRIVATE sw::sw)

enable_testing()
add_test(NAME sw.package COMMAND sw_package_smoke)
set_tests_properties(sw.package PROPERTIES
  PASS_REGULAR_EXPRESSION "Hello, package smoke test!")

get_target_property(sw_library_type sw::sw TYPE)
if(WIN32 AND sw_library_type STREQUAL "SHARED_LIBRARY")
  set_tests_properties(sw.package PROPERTIES ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:$<TARGET_FILE_DIR:sw::sw>")
endif()
