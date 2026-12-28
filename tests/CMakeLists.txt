find_package(GTest CONFIG REQUIRED)
include(GoogleTest)

# Discover tests with the same runtime environment used to run them.
if(WEFT_SANITIZER)
  set(CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
endif()

add_executable(
  hello_test
  hello_test.cc
)
target_link_libraries(
  hello_test
  PRIVATE
    GTest::gtest_main
    weft
)

gtest_discover_tests(hello_test)

add_executable(cache_remap_test ${CMAKE_CURRENT_SOURCE_DIR}/utils/cache_remap_test.cc)
target_link_libraries(cache_remap_test PRIVATE GTest::gtest_main weft)
gtest_discover_tests(cache_remap_test)

add_executable(scope_guard_test ${CMAKE_CURRENT_SOURCE_DIR}/utils/scope_guard_test.cc)
target_link_libraries(scope_guard_test PRIVATE GTest::gtest_main weft)
gtest_discover_tests(scope_guard_test)

add_executable(scq_test ${CMAKE_CURRENT_SOURCE_DIR}/queue/mpmc_queue_test.cc)
target_compile_definitions(scq_test PRIVATE DEBUG)
target_link_libraries(scq_test PRIVATE GTest::gtest_main weft)
gtest_discover_tests(scq_test PROPERTIES LABELS experimental-queue TIMEOUT 30)

add_executable(
  queue_test
  ${CMAKE_CURRENT_SOURCE_DIR}/queue/umpmc_queue_test.cc
)
target_link_libraries(
  queue_test
  PRIVATE
    GTest::gtest_main
    weft
)

set(lscq_test_properties LABELS experimental-queue TIMEOUT 30)
if(WEFT_SANITIZER STREQUAL "address" AND NOT WIN32)
  # LSCQ deliberately retains all segments until reclamation lands (#26).
  list(APPEND lscq_test_properties ENVIRONMENT_MODIFICATION
       "ASAN_OPTIONS=string_append::detect_leaks=0")
endif()
gtest_discover_tests(queue_test PROPERTIES ${lscq_test_properties})
