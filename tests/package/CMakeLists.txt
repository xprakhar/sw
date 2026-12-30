cmake_minimum_required(VERSION 3.25)
project(weft_package_smoke LANGUAGES CXX)

find_package(weft CONFIG REQUIRED)
add_executable(weft_package_smoke main.cxx)
target_link_libraries(weft_package_smoke PRIVATE weft::weft)

enable_testing()
add_test(NAME weft.package COMMAND weft_package_smoke)
set_tests_properties(weft.package PROPERTIES
  PASS_REGULAR_EXPRESSION "Hello, package smoke test!")

get_target_property(weft_library_type weft::weft TYPE)
if(WIN32 AND weft_library_type STREQUAL "SHARED_LIBRARY")
  set_tests_properties(weft.package PROPERTIES ENVIRONMENT_MODIFICATION
    "PATH=path_list_prepend:$<TARGET_FILE_DIR:weft::weft>")
endif()
