#include <gtest/gtest.h>

#include <weft/greet.hxx>

// Demonstrate some basic assertions.
TEST(HelloTest, BasicAssertions) {
  // Expect two strings not to be equal.
  EXPECT_STRNE("hello", "world");
  // Expect equality.
  EXPECT_EQ(7 * 6, 42);
}

TEST(HelloTest, CanUseSwLibrary) {
  EXPECT_NO_THROW(greet("World"));
}
