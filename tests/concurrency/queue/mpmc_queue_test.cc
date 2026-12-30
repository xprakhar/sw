#include <gtest/gtest.h>
#include <weft/queue/mpmc_queue.hxx>
#include <algorithm>
#include <array>
#include <barrier>
#include <thread>

TEST(SCQTest, ConcurrentHandoffPreservesFIFOOrder) {
  constexpr int rounds = 128;
  weft::mpmc_queue<int, 2> queue;
  ASSERT_TRUE(queue.push(0));
  std::barrier phase(2);
  std::array<bool, rounds> removed{};
  std::array<int, rounds> values{};

  std::thread consumer([&] {
    for (int round = 0; round < rounds; ++round) {
      phase.arrive_and_wait();
      removed[round] = queue.pop(values[round]);
      phase.arrive_and_wait();
    }
  });

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    // Append while the consumer removes the item published in the prior round.
    // One slot is free at the start of every round, regardless of scheduling.
    phase.arrive_and_wait();
    EXPECT_TRUE(queue.push(round + 1));
    phase.arrive_and_wait();
  }
  consumer.join();

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    EXPECT_TRUE(removed[round]);
    EXPECT_EQ(values[round], round);
  }
  int value = -1;
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, rounds);
  EXPECT_FALSE(queue.pop(value));
}

TEST(SCQTest, ConcurrentBatchesDeliverEveryItemExactlyOnce) {
  constexpr int workers = 4;
  constexpr int rounds = 64;
  weft::mpmc_queue<int, workers> queue;
  std::barrier phase(workers);
  std::array<std::thread, workers> threads;
  std::array<std::array<bool, workers>, rounds> inserted{};
  std::array<std::array<bool, workers>, rounds> removed{};
  std::array<std::array<int, workers>, rounds> values{};

  for (int worker = 0; worker < workers; ++worker) {
    threads[worker] = std::thread([&, worker] {
      for (int round = 0; round < rounds; ++round) {
        // Separate full-capacity production and consumption.
        inserted[round][worker] = queue.push(round * workers + worker);
        phase.arrive_and_wait();
        removed[round][worker] = queue.pop(values[round][worker]);
        phase.arrive_and_wait();
      }
    });
  }
  for (auto &thread : threads) {
    thread.join();
  }

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    std::sort(values[round].begin(), values[round].end());
    for (int worker = 0; worker < workers; ++worker) {
      SCOPED_TRACE(worker);
      EXPECT_TRUE(inserted[round][worker]);
      EXPECT_TRUE(removed[round][worker]);
      EXPECT_EQ(values[round][worker], round * workers + worker);
    }
  }
  int value = -1;
  EXPECT_FALSE(queue.pop(value));
}
