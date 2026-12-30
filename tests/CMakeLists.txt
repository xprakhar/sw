find_package(GTest CONFIG REQUIRED)
find_package(Threads REQUIRED)
include(GoogleTest)

# Discovery must use the same sanitizer environment as the tests.
if(WEFT_SANITIZER)
  set(CMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)
endif()

function(weft_gtest target source labels)
  add_executable(${target} "${source}")
  target_link_libraries(${target} PRIVATE GTest::gtest_main weft Threads::Threads)
  gtest_discover_tests(${target} PROPERTIES LABELS "${labels}" TIMEOUT 30 ${ARGN})
endfunction()

weft_gtest(weft_hello_test unit/hello_test.cc "unit")
weft_gtest(weft_cache_remap_test unit/utils/cache_remap_test.cc "unit")
weft_gtest(weft_scope_guard_test unit/utils/scope_guard_test.cc "unit")
weft_gtest(weft_mpmc_unit_test unit/queue/mpmc_queue_test.cc "bounded-queue")
# Keep the test-only queue definition in this executable. The library does
# not compile the queue header, and no other test executable uses this flag.
target_compile_definitions(weft_mpmc_unit_test PRIVATE WEFT_MPMC_QUEUE_TEST_ACCESS)
weft_gtest(weft_mpmc_concurrency_test concurrency/queue/mpmc_queue_test.cc
           "bounded-queue")
weft_gtest(weft_mpmc_history_test concurrency/queue/mpmc_history_test.cc
           "bounded-queue")

# These queues still retain segments. Keep leak suppression scoped to LSCQ,
# and keep known non-gating stress separate from deterministic tests.
set(lscq_properties)
if(WEFT_SANITIZER STREQUAL "address" AND NOT WIN32)
  list(APPEND lscq_properties ENVIRONMENT_MODIFICATION
       "ASAN_OPTIONS=string_append::detect_leaks=0")
endif()
weft_gtest(weft_umpmc_unit_test unit/queue/umpmc_queue_test.cc
           "unbounded-queue" ${lscq_properties})
weft_gtest(weft_umpmc_stress_test concurrency/queue/umpmc_queue_stress_test.cc
           "non-gating" ${lscq_properties})

# Native smoke tests for positive GenMC models. The model checker runs these
# same translation units independently; never run expected-failure controls
# as normal native tests. pthread is only used on POSIX.
if(UNIX)
  foreach(model IN ITEMS producer_consumer recycle_handoff finalization mpmc_exact_once)
    add_executable(weft_model_${model} "${PROJECT_SOURCE_DIR}/genmc/queue/${model}.cxx")
    target_link_libraries(weft_model_${model} PRIVATE weft Threads::Threads)
    target_compile_options(weft_model_${model} PRIVATE -UNDEBUG)
    add_test(NAME model.${model} COMMAND weft_model_${model})
    set_tests_properties(model.${model} PROPERTIES LABELS "bounded-queue" TIMEOUT 30)
  endforeach()
endif()
