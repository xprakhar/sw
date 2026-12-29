#include <gtest/gtest.h>
#include <weft/queue/umpmc_queue.hxx>

#include <atomic>
#include <latch>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

TEST(LSCQTest, StoresMoreThanOneRingBuffer) {
  weft::umpmc_queue<int, 4> queue;

  for (int i = 0; i < 100; ++i) {
    queue.push(i);
  }

  for (int i = 0; i < 100; ++i) {
    int value = -1;
    ASSERT_TRUE(queue.pop(value));
    EXPECT_EQ(value, i);
  }

  int value = -1;
  EXPECT_FALSE(queue.pop(value));
}

TEST(LSCQTest, RetriesMoveWhenSegmentFinalizesDuringAssignment) {
  struct Payload {
    std::unique_ptr<int> value;
    std::latch *started = nullptr;
    std::latch *resume = nullptr;

    explicit Payload(std::unique_ptr<int> item = {},
                     std::latch *started = nullptr, std::latch *resume = nullptr)
        : value(std::move(item)), started(started), resume(resume) {}
    Payload(Payload &&) noexcept = default;

    Payload &operator=(Payload &&source) noexcept {
      value = std::move(source.value);
      if (auto *signal = std::exchange(source.started, nullptr)) {
        signal->count_down();
        source.resume->wait();
      }
      return *this;
    }
  };

  weft::umpmc_queue<Payload, 1> queue;
  std::latch started(1);
  std::latch resume(1);
  Payload delayed{std::make_unique<int>(1), &started, &resume};
  std::thread producer([&] { queue.push(std::move(delayed)); });

  started.wait();
  // The delayed producer holds the only slot; this push seals its segment.
  queue.push(Payload{std::make_unique<int>(2)});
  resume.count_down();
  producer.join();

  Payload output;
  ASSERT_TRUE(queue.pop(output));
  ASSERT_NE(output.value, nullptr);
  EXPECT_EQ(*output.value, 2);
  ASSERT_TRUE(queue.pop(output));
  ASSERT_NE(output.value, nullptr);
  EXPECT_EQ(*output.value, 1);
  EXPECT_FALSE(queue.pop(output));
}

TEST(LSCQTest, EmplacesCopyOnlyPayloadAcrossSegments) {
  struct CopyOnly {
    int value = -1;

    CopyOnly() = default;
    explicit CopyOnly(int v) : value(v) {}
    CopyOnly(const CopyOnly &) = default;
    CopyOnly &operator=(const CopyOnly &) = default;
    CopyOnly &operator=(CopyOnly &&) = delete;
  };

  weft::umpmc_queue<CopyOnly, 2> queue;
  CopyOnly input(1);
  queue.push(input);
  queue.push(CopyOnly(2));
  queue.emplace(3);
  queue.emplace(4);
  queue.emplace(5);

  CopyOnly output;
  for (int expected = 1; expected <= 5; ++expected) {
    ASSERT_TRUE(queue.pop(output));
    EXPECT_EQ(output.value, expected);
  }
  EXPECT_FALSE(queue.pop(output));
}
