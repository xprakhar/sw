#include <gtest/gtest.h>
#include <weft/queue/lscq.hxx>

#include <atomic>
#include <latch>
#include <memory>
#include <utility>
#include <thread>
#include <vector>

TEST(LSCQTest, StoresMoreThanOneRingBuffer) {
  weft::LSCQ<int, 4> queue;

  for (int i = 0; i < 100; ++i) {
    queue.enqueue(i);
  }

  for (int i = 0; i < 100; ++i) {
    int value = -1;
    ASSERT_TRUE(queue.try_dequeue(value));
    EXPECT_EQ(value, i);
  }

  int value = -1;
  EXPECT_FALSE(queue.try_dequeue(value));
}

TEST(LSCQTest, RetriesMoveWhenSegmentFinalizesDuringAssignment) {
  struct Payload {
    std::unique_ptr<int> value;
    std::latch *started = nullptr;
    std::latch *resume = nullptr;

    Payload &operator=(Payload &&source) noexcept {
      value = std::move(source.value);
      if (auto *signal = std::exchange(source.started, nullptr)) {
        signal->count_down();
        source.resume->wait();
      }
      return *this;
    }
  };

  weft::LSCQ<Payload, 1> queue;
  std::latch started(1);
  std::latch resume(1);
  Payload delayed{std::make_unique<int>(1), &started, &resume};
  std::thread producer([&] { queue.enqueue(std::move(delayed)); });

  started.wait();
  // The delayed producer holds the only slot; this enqueue seals its segment.
  queue.enqueue(Payload{std::make_unique<int>(2)});
  resume.count_down();
  producer.join();

  Payload output;
  ASSERT_TRUE(queue.try_dequeue(output));
  ASSERT_NE(output.value, nullptr);
  EXPECT_EQ(*output.value, 2);
  ASSERT_TRUE(queue.try_dequeue(output));
  ASSERT_NE(output.value, nullptr);
  EXPECT_EQ(*output.value, 1);
  EXPECT_FALSE(queue.try_dequeue(output));
}

TEST(LSCQTest, EmplacesCopyOnlyPayloadAcrossSegments) {
  struct CopyOnly {
    int value = -1;

    CopyOnly() = default;
    explicit CopyOnly(int v) : value(v) {}
    CopyOnly &operator=(const CopyOnly &) = default;
    CopyOnly &operator=(CopyOnly &&) = delete;
  };

  weft::LSCQ<CopyOnly, 2> queue;
  CopyOnly input(1);
  queue.enqueue(input);
  queue.enqueue(CopyOnly(2));
  queue.emplace(3);
  queue.emplace(4);
  queue.emplace(5);

  CopyOnly output;
  for (int expected = 1; expected <= 5; ++expected) {
    ASSERT_TRUE(queue.try_dequeue(output));
    EXPECT_EQ(output.value, expected);
  }
  EXPECT_FALSE(queue.try_dequeue(output));
}

TEST(LSCQTest, SupportsConcurrentProducersAndConsumers) {
  constexpr int producerCount = 4;
  constexpr int perProducer = 1000;
  constexpr int total = producerCount * perProducer;

  weft::LSCQ<int, 4> queue;
  std::vector<std::atomic<bool>> seen(total);
  for (auto &entry : seen) {
    entry.store(false, std::memory_order_relaxed);
  }

  std::vector<std::thread> producers;
  for (int producer = 0; producer < producerCount; ++producer) {
    producers.emplace_back([&, producer] {
      for (int i = 0; i < perProducer; ++i) {
        queue.enqueue(producer * perProducer + i);
      }
    });
  }

  std::atomic<int> consumed{0};
  std::vector<std::thread> consumers;
  for (int consumer = 0; consumer < producerCount; ++consumer) {
    consumers.emplace_back([&] {
      while (consumed.load(std::memory_order_relaxed) < total) {
        int value = -1;
        if (queue.try_dequeue(value)) {
          ASSERT_GE(value, 0);
          ASSERT_LT(value, total);
          EXPECT_FALSE(seen[value].exchange(true));
          consumed.fetch_add(1, std::memory_order_relaxed);
        } else {
          std::this_thread::yield();
        }
      }
    });
  }

  for (auto &producer : producers) {
    producer.join();
  }
  for (auto &consumer : consumers) {
    consumer.join();
  }

  EXPECT_EQ(consumed.load(std::memory_order_relaxed), total);
}
