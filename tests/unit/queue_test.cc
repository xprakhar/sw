#include <gtest/gtest.h>
#include <weft/queue/lscq.hxx>

#include <atomic>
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
