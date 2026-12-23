cmake_minimum_required(VERSION 4.5)

find_package(GTest CONFIG REQUIRED)

add_executable(
  hello_test
  hello_test.cc
)
target_link_libraries(
  hello_test
  PRIVATE
    GTest::gtest_main
    sw
)

include(GoogleTest)
gtest_discover_tests(hello_test)

add_executable(
  queue_test
  queue_test.cc
)
target_link_libraries(
  queue_test
  PRIVATE
    GTest::gtest_main
    sw
)

gtest_discover_tests(queue_test)