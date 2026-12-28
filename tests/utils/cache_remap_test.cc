#include <gtest/gtest.h>
#include <weft/queue/mpmc_queue.hxx>
#include <weft/utils/cache_remap.hxx>

#include <array>
#include <cstdint>

namespace {

using DefaultLayout = weft::CacheRemap<unsigned char, 2 * weft::CacheLineBytes>;
static_assert(DefaultLayout::remap(1) == weft::CacheLineBytes);
static_assert(alignof(weft::mpmc_queue<int, 32, false>) >=
              DefaultLayout::line_bytes);
#if defined(__cpp_lib_hardware_interference_size)
static_assert(
    !std::has_single_bit(std::hardware_destructive_interference_size) ||
    DefaultLayout::line_bytes == std::hardware_destructive_interference_size);
#else
static_assert(DefaultLayout::line_bytes == 64);
#endif

static_assert(weft::CacheRemap<int, 1>::remap(9) == 0);
static_assert(weft::CacheRemap<std::uint64_t, 8, 64>::remap(15) == 7);
static_assert(weft::CacheRemap<std::uint64_t, 32, 128>::remap(1) == 16);
static_assert(weft::CacheRemap<std::uint64_t, 16, 8>::remap(19) == 3);
static_assert(weft::CacheRemap<std::uint64_t, 16, 4>::remap(19) == 3);
static_assert(weft::CacheRemap<char[3], 64>::remap(67) == 3);

TEST(CacheRemapTest, VisitsEveryLineBeforeReusingOne) {
  using Layout = weft::CacheRemap<std::uint32_t, 32, 32>;
  std::array<bool, 32> seen{};
  for (std::size_t i = 0; i < seen.size(); ++i) {
    const auto slot = Layout::remap(i);
    ASSERT_LT(slot, seen.size());
    EXPECT_FALSE(seen[slot]);
    seen[slot] = true;
    EXPECT_EQ(slot / 8, i % 4);
    EXPECT_EQ(Layout::remap(i + seen.size()), slot);
  }
}

TEST(CacheRemapTest, MultiLineQueueReusesAllSlotsInOrder) {
  weft::mpmc_queue<int, 32, false> queue;
  for (int base = 0; base < 256; base += 32) {
    for (int i = 0; i < 32; ++i) {
      ASSERT_TRUE(queue.push(base + i));
    }
    for (int i = 0; i < 32; ++i) {
      int value = -1;
      ASSERT_TRUE(queue.pop(value));
      EXPECT_EQ(value, base + i);
    }
  }
}

} // namespace
