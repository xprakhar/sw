#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <cstdint>
#include <deque>
#include <memory>
#include <random>
#include <thread>
#include <utility>

#include "queue/scq.hxx"

namespace {

TEST(SCQTest, EmptyDequeueLeavesOutputUnchanged) {
  weft::SCQ<int, 4> queue;
  int value = 42;

  EXPECT_EQ(queue.try_dequeue(value), -1);
  EXPECT_EQ(value, 42);
  queue.reset_threshold();
  for (int attempt = 0; attempt < 16; ++attempt) {
    EXPECT_EQ(queue.try_dequeue(value), -1);
    EXPECT_EQ(value, 42);
  }

  ASSERT_EQ(queue.try_enqueue(7), 0);
  ASSERT_EQ(queue.try_dequeue(value), 0);
  EXPECT_EQ(value, 7);
}

TEST(SCQTest, FullQueueRejectsOverflowAndDrainsInFIFOOrder) {
  weft::SCQ<int, 4> queue;
  for (int i = 0; i < 4; ++i) {
    ASSERT_EQ(queue.try_enqueue(i), 0);
  }
  EXPECT_EQ(queue.try_enqueue(4), -1);

  int value = -1;
  for (int i = 0; i < 4; ++i) {
    ASSERT_EQ(queue.try_dequeue(value), 0);
    EXPECT_EQ(value, i);
  }
  EXPECT_EQ(queue.try_dequeue(value), -1);

  // Overflow seals the allocation queue; releasing slots does not reopen it.
  EXPECT_EQ(queue.try_enqueue(5), -1);
  EXPECT_EQ(queue.try_dequeue(value), -1);
  EXPECT_EQ(value, 3);
}

TEST(SCQTest, CapacityOneReusesItsSlotAcrossCycles) {
  weft::SCQ<int, 1> queue;
  for (int i = 0; i < 64; ++i) {
    SCOPED_TRACE(i);
    ASSERT_EQ(queue.try_enqueue(i), 0);
    int value = -1;
    ASSERT_EQ(queue.try_dequeue(value), 0);
    EXPECT_EQ(value, i);
    EXPECT_EQ(queue.try_dequeue(value), -1);
    EXPECT_EQ(value, i);
  }
}

TEST(SCQTest, MatchesFIFOModelAcrossMixedOperations) {
  constexpr std::size_t capacity = 8;
  weft::SCQ<int, capacity> queue;
  std::deque<int> expected;
  std::mt19937 random(0x5C0);

  for (int step = 0; step < 2048; ++step) {
    SCOPED_TRACE(step);
    // Fill all slots, but leave the overflow/finalization path to its own test.
    if (expected.size() < capacity && (random() & 1u) != 0) {
      ASSERT_EQ(queue.try_enqueue(step), 0);
      expected.push_back(step);
    } else {
      int value = -1;
      if (expected.empty()) {
        EXPECT_EQ(queue.try_dequeue(value), -1);
        EXPECT_EQ(value, -1);
      } else {
        ASSERT_EQ(queue.try_dequeue(value), 0);
        EXPECT_EQ(value, expected.front());
        expected.pop_front();
      }
    }
  }

  for (int item : expected) {
    int value = -1;
    ASSERT_EQ(queue.try_dequeue(value), 0);
    EXPECT_EQ(value, item);
  }
  int value = -1;
  EXPECT_EQ(queue.try_dequeue(value), -1);
}

TEST(SCQTest, SupportsCopyAndMoveEnqueue) {
  weft::SCQ<int, 2> copies;
  const int input = 41;
  copies.try_enqueue(input);
  int number = -1;
  ASSERT_EQ(copies.try_dequeue(number), 0);
  EXPECT_EQ(number, input);

  weft::SCQ<std::unique_ptr<int>, 2> moves;
  auto owned = std::make_unique<int>(42);
  const int *address = owned.get();
  moves.try_enqueue(std::move(owned));
  EXPECT_EQ(owned, nullptr);
  ASSERT_EQ(moves.try_enqueue(std::make_unique<int>(43)), 0);

  ASSERT_EQ(moves.try_dequeue(owned), 0);
  EXPECT_EQ(owned.get(), address);
  ASSERT_EQ(moves.try_dequeue(owned), 0);
  ASSERT_NE(owned, nullptr);
  EXPECT_EQ(*owned, 43);
}

TEST(SCQTest, EmplacesFromMultipleArguments) {
  weft::SCQ<std::pair<int, int>, 2> queue;
  ASSERT_EQ(queue.try_emplace(12, 34), 0);
  std::pair<int, int> value;
  ASSERT_EQ(queue.try_dequeue(value), 0);
  EXPECT_EQ(value, std::make_pair(12, 34));
}

TEST(SCQTest, FinalizeKeepsPendingItemsAndRejectsFurtherEnqueues) {
  weft::SCQ<int, 4> queue;
  ASSERT_EQ(queue.try_enqueue(1), 0);
  ASSERT_EQ(queue.try_enqueue(2), 0);
  queue.finalize();
  queue.finalize();

  // More failures than the number of free slots exercise index recycling.
  for (int attempt = 0; attempt < 8; ++attempt) {
    EXPECT_EQ(queue.try_enqueue(3), -1);
  }

  int value = -1;
  ASSERT_EQ(queue.try_dequeue(value), 0);
  EXPECT_EQ(value, 1);
  ASSERT_EQ(queue.try_dequeue(value), 0);
  EXPECT_EQ(value, 2);
  EXPECT_EQ(queue.try_dequeue(value), -1);

  queue.reset_threshold();
  EXPECT_EQ(queue.try_enqueue(4), -1);
  EXPECT_EQ(queue.try_dequeue(value), -1);
  EXPECT_EQ(value, 2);
}

TEST(SCQTest, ConcurrentHandoffPreservesFIFOOrder) {
  constexpr int rounds = 128;
  weft::SCQ<int, 2> queue;
  ASSERT_EQ(queue.try_enqueue(0), 0);
  std::barrier phase(2);
  std::array<int, rounds> removed{};
  std::array<int, rounds> values{};

  std::thread consumer([&] {
    for (int round = 0; round < rounds; ++round) {
      phase.arrive_and_wait();
      removed[round] = queue.try_dequeue(values[round]);
      phase.arrive_and_wait();
    }
  });

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    // Append while the consumer removes the item published in the prior round.
    // One slot is free at the start of every round, regardless of scheduling.
    phase.arrive_and_wait();
    EXPECT_EQ(queue.try_enqueue(round + 1), 0);
    phase.arrive_and_wait();
  }
  consumer.join();

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    EXPECT_EQ(removed[round], 0);
    EXPECT_EQ(values[round], round);
  }
  int value = -1;
  ASSERT_EQ(queue.try_dequeue(value), 0);
  EXPECT_EQ(value, rounds);
  EXPECT_EQ(queue.try_dequeue(value), -1);
}

TEST(SCQTest, ConcurrentBatchesDeliverEveryItemExactlyOnce) {
  constexpr int workers = 4;
  constexpr int rounds = 64;
  weft::SCQ<int, workers> queue;
  std::barrier phase(workers);
  std::array<std::thread, workers> threads;
  std::array<std::array<int, workers>, rounds> inserted{};
  std::array<std::array<int, workers>, rounds> removed{};
  std::array<std::array<int, workers>, rounds> values{};

  for (int worker = 0; worker < workers; ++worker) {
    threads[worker] = std::thread([&, worker] {
      for (int round = 0; round < rounds; ++round) {
        // Separate full-capacity production and consumption so no worker
        // retries an overflow, which would finalize the queue.
        inserted[round][worker] = queue.try_enqueue(round * workers + worker);
        phase.arrive_and_wait();
        removed[round][worker] = queue.try_dequeue(values[round][worker]);
        phase.arrive_and_wait();
      }
    });
  }
  for (auto &thread : threads) {
    thread.join();
  }

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    EXPECT_EQ(inserted[round], (std::array<int, workers>{}));
    EXPECT_EQ(removed[round], (std::array<int, workers>{}));
    std::sort(values[round].begin(), values[round].end());
    for (int worker = 0; worker < workers; ++worker) {
      EXPECT_EQ(values[round][worker], round * workers + worker);
    }
  }
  int value = -1;
  EXPECT_EQ(queue.try_dequeue(value), -1);
}

TEST(SCQIndexQueueTest, SeededQueueContainsEachIndexExactlyOnce) {
  weft::_detail::SCQ_IndexQueue<4> queue(false);
  std::uint32_t index = 0;
  for (std::uint32_t expected = 0; expected < 4; ++expected) {
    ASSERT_EQ(queue.try_dequeue(index), 0);
    EXPECT_EQ(index, expected);
  }
  EXPECT_EQ(queue.try_dequeue(index), -1);

  queue.enqueue(3);
  ASSERT_EQ(queue.try_dequeue(index), 0);
  EXPECT_EQ(index, 3u);
}

TEST(SCQIndexQueueTest, RetriesBusySlotsAndSkipsFailedTicketsInFIFOOrder) {
  using Queue = weft::_detail::SCQ_IndexQueue<2>;
  Queue queue;
  for (std::uint32_t index = 0; index < Queue::Capacity; ++index) {
    ASSERT_EQ(queue.try_enqueue(index), 0);
  }
  ASSERT_EQ(queue.try_enqueue(0), -1); // First slot is still occupied.

  std::uint32_t index = Queue::NilIndex;
  ASSERT_EQ(queue.try_dequeue(index), 0);
  EXPECT_EQ(index, 0u);
  queue.enqueue(0); // Must skip the occupied slots before reusing slot zero.

  for (std::uint32_t expected = 1; expected < Queue::Capacity; ++expected) {
    ASSERT_EQ(queue.try_dequeue(index), 0);
    EXPECT_EQ(index, expected);
  }
  ASSERT_EQ(queue.try_dequeue(index), 0);
  EXPECT_EQ(index, 0u);
  EXPECT_EQ(queue.try_dequeue(index), -1);
}

TEST(SCQIndexQueueTest, ExhaustedScanBudgetRecoversAfterThresholdReset) {
  using Queue = weft::_detail::SCQ_IndexQueue<2>;
  Queue queue;
  for (std::uint32_t index = 0; index < Queue::Capacity; ++index) {
    ASSERT_EQ(queue.try_enqueue(index), 0);
  }
  // Leave more holes than one dequeue is allowed to scan.
  for (std::size_t attempt = 0; attempt < Queue::Threshold + 2; ++attempt) {
    ASSERT_EQ(queue.try_enqueue(0), -1);
  }

  std::uint32_t index = Queue::NilIndex;
  for (std::uint32_t expected = 0; expected < Queue::Capacity; ++expected) {
    ASSERT_EQ(queue.try_dequeue(index), 0);
    EXPECT_EQ(index, expected);
  }
  ASSERT_EQ(queue.try_enqueue(7), 0);
  EXPECT_EQ(queue.try_dequeue(index), -1);
  EXPECT_EQ(queue.try_dequeue(index), -1);

  queue.reset_threshold();
  ASSERT_EQ(queue.try_dequeue(index), 0);
  EXPECT_EQ(index, 7u);
  EXPECT_EQ(queue.try_dequeue(index), -1);
}

TEST(SCQIndexQueueTest, EnqueuesAndDequeuesAcrossPackedCycleRollover) {
  using Queue = weft::_detail::SCQ_IndexQueue<2>;
  Queue queue(true, Queue::CycleMask - 1);

  std::uint32_t index = Queue::NilIndex;
  for (std::uint32_t expected = 0; expected < 2 * Queue::Capacity; ++expected) {
    SCOPED_TRACE(expected);
    ASSERT_EQ(queue.try_enqueue(expected), 0);
    ASSERT_EQ(queue.try_dequeue(index), 0);
    EXPECT_EQ(index, expected);
  }
  EXPECT_EQ(queue.try_dequeue(index), -1);
}

TEST(SCQTicketsTest, CatchupPreservesAConcurrentFinalize) {
  using Tickets = weft::_detail::SCQ_Tickets;
  Tickets tickets(4, 4);
  const auto nextHead = tickets.reserve_head() + 1;
  const auto observedTail = tickets.current_tail();

  tickets.finalize();
  EXPECT_TRUE(tickets.catchup_if_empty(observedTail, nextHead));
  EXPECT_EQ(tickets.current_tail(), Tickets::FinalizeBit | nextHead);
  EXPECT_EQ(tickets.reserve_tail(), Tickets::FinalizeBit | nextHead);
}

TEST(SCQTicketsTest, StaleCatchupDoesNotRewindAnAdvancedTail) {
  weft::_detail::SCQ_Tickets tickets(4, 4);
  const auto nextHead = tickets.reserve_head() + 1;
  const auto observedTail = tickets.current_tail();

  // A producer can advance tail between the dequeuer's load and catch-up CAS.
  EXPECT_EQ(tickets.reserve_tail(), 4u);
  EXPECT_EQ(tickets.reserve_tail(), 5u);
  EXPECT_TRUE(tickets.catchup_if_empty(observedTail, nextHead));
  EXPECT_EQ(tickets.current_tail(), 6u);
}

} // namespace
