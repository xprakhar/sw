#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <barrier>
#include <concepts>
#include <cstdint>
#include <deque>
#include <memory>
#include <random>
#include <stdexcept>
#include <thread>
#include <utility>

#include <weft/queue/scq.hxx>
#include <weft/utils/scope_guard.hxx>

namespace weft::_detail {
template <std::size_t Size> struct SCQIndexQueueTestAccess {
  using Queue = SCQ_IndexQueue<Size>;

  static constexpr auto Capacity = Queue::Capacity;
  static constexpr auto Threshold = Queue::Threshold;
  static constexpr auto NilIndex = Queue::NilIndex;
  static constexpr auto CycleMask = Queue::CycleMask;

  static bool try_enqueue(Queue &queue, std::uint32_t index) noexcept {
    return queue.try_enqueue(index);
  }
};
} // namespace weft::_detail

namespace {

template <typename Callback>
concept CanMakeScopeGuard = requires(Callback &&callback) {
  weft::make_scope_guard(std::forward<Callback>(callback));
};

// This translation unit includes SCQ before scope_guard.
static_assert(!CanMakeScopeGuard<decltype([] {})>);
static_assert(CanMakeScopeGuard<decltype([]() noexcept {})>);

// The fixed-storage public API always reports Full/Empty using bool. The
// internal index queue instead reports a failed enqueue only when sealable.
template <typename Q>
concept FinalizableQueue = requires(Q &queue) {
  { queue.finalize() } noexcept -> std::same_as<void>;
};

template <typename Q, typename Result>
concept IndexQueueAPI = requires(Q &queue, std::uint32_t &index) {
  { queue.enqueue(index) } noexcept -> std::same_as<Result>;
  { queue.dequeue(index) } noexcept -> std::same_as<bool>;
  { queue.reset_threshold() } noexcept -> std::same_as<void>;
};

template <typename Q>
concept IntSCQAPI = requires(Q &queue, int &item) {
  { queue.try_enqueue(item) } noexcept -> std::same_as<bool>;
  { queue.try_enqueue(1) } noexcept -> std::same_as<bool>;
  { queue.try_emplace(1) } noexcept -> std::same_as<bool>;
  { queue.try_dequeue(item) } noexcept -> std::same_as<bool>;
  { queue.reset_threshold() } noexcept -> std::same_as<void>;
};

using NonFinalizableIndexQueue = weft::_detail::SCQ_IndexQueue<4>;
using FinalizableIndexQueue = weft::_detail::SCQ_IndexQueue<4, true>;

static_assert(IndexQueueAPI<NonFinalizableIndexQueue, void>);
static_assert(IndexQueueAPI<FinalizableIndexQueue, bool>);
static_assert(!FinalizableQueue<NonFinalizableIndexQueue>);
static_assert(FinalizableQueue<FinalizableIndexQueue>);

static_assert(IntSCQAPI<weft::SCQ<int, 4>>);
static_assert(IntSCQAPI<weft::SCQ<int, 4, true>>);
static_assert(!FinalizableQueue<weft::SCQ<int, 4>>);
static_assert(FinalizableQueue<weft::SCQ<int, 4, true>>);

TEST(SCQTest, EmptyDequeueLeavesOutputUnchanged) {
  weft::SCQ<int, 4> queue;
  int value = 42;

  EXPECT_FALSE(queue.try_dequeue(value));
  EXPECT_EQ(value, 42);
  queue.reset_threshold();
  for (int attempt = 0; attempt < 16; ++attempt) {
    EXPECT_FALSE(queue.try_dequeue(value));
    EXPECT_EQ(value, 42);
  }

  ASSERT_TRUE(queue.try_enqueue(7));
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 7);
}

TEST(SCQTest, FullQueueRejectsOverflowAndCanBeRefilled) {
  weft::SCQ<int, 4> queue;
  for (int round = 0; round < 256; ++round) {
    SCOPED_TRACE(round);
    for (int i = 0; i < 4; ++i) {
      ASSERT_TRUE(queue.try_enqueue(round * 4 + i));
    }
    EXPECT_FALSE(queue.try_enqueue(-1));
    int value = -1;
    for (int i = 0; i < 4; ++i) {
      ASSERT_TRUE(queue.try_dequeue(value));
      EXPECT_EQ(value, round * 4 + i);
    }
    EXPECT_FALSE(queue.try_dequeue(value));
  }
}

TEST(SCQTest, CapacityOneReusesItsSlotAcrossCycles) {
  weft::SCQ<int, 1> queue;
  for (int i = 0; i < 64; ++i) {
    SCOPED_TRACE(i);
    ASSERT_TRUE(queue.try_enqueue(i));
    int value = -1;
    ASSERT_TRUE(queue.try_dequeue(value));
    EXPECT_EQ(value, i);
    EXPECT_FALSE(queue.try_dequeue(value));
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
    // Fill all slots, but leave overflow to its own test.
    if (expected.size() < capacity && (random() & 1u) != 0) {
      ASSERT_TRUE(queue.try_enqueue(step));
      expected.push_back(step);
    } else {
      int value = -1;
      if (expected.empty()) {
        EXPECT_FALSE(queue.try_dequeue(value));
        EXPECT_EQ(value, -1);
      } else {
        ASSERT_TRUE(queue.try_dequeue(value));
        EXPECT_EQ(value, expected.front());
        expected.pop_front();
      }
    }
  }

  for (int item : expected) {
    int value = -1;
    ASSERT_TRUE(queue.try_dequeue(value));
    EXPECT_EQ(value, item);
  }
  int value = -1;
  EXPECT_FALSE(queue.try_dequeue(value));
}

TEST(SCQTest, SupportsCopyAndMoveEnqueue) {
  weft::SCQ<int, 2> copies;
  const int input = 41;
  ASSERT_TRUE(copies.try_enqueue(input));
  int number = -1;
  ASSERT_TRUE(copies.try_dequeue(number));
  EXPECT_EQ(number, input);

  weft::SCQ<std::unique_ptr<int>, 2> moves;
  auto owned = std::make_unique<int>(42);
  const int *address = owned.get();
  ASSERT_TRUE(moves.try_enqueue(std::move(owned)));
  EXPECT_EQ(owned, nullptr);
  ASSERT_TRUE(moves.try_enqueue(std::make_unique<int>(43)));

  ASSERT_TRUE(moves.try_dequeue(owned));
  EXPECT_EQ(owned.get(), address);
  ASSERT_TRUE(moves.try_dequeue(owned));
  ASSERT_NE(owned, nullptr);
  EXPECT_EQ(*owned, 43);
}

TEST(SCQTest, EnqueueAssignsWithoutCopyOrMoveConstruction) {
  struct AssignOnly {
    int value = 0;

    AssignOnly() = default;
    AssignOnly(const AssignOnly &) = delete;
    AssignOnly(AssignOnly &&) = delete;
    AssignOnly &operator=(const AssignOnly &) noexcept = default;
    AssignOnly &operator=(AssignOnly &&other) noexcept {
      value = std::exchange(other.value, 0);
      return *this;
    }
  };

  weft::SCQ<AssignOnly, 2> queue;
  AssignOnly item;
  item.value = 7;
  ASSERT_TRUE(queue.try_enqueue(item));
  EXPECT_EQ(item.value, 7);
  item.value = 8;
  ASSERT_TRUE(queue.try_enqueue(std::move(item)));
  EXPECT_EQ(item.value, 0);

  ASSERT_TRUE(queue.try_dequeue(item));
  EXPECT_EQ(item.value, 7);
  ASSERT_TRUE(queue.try_dequeue(item));
  EXPECT_EQ(item.value, 8);
}

TEST(SCQTest, DequeuesCopyOnlyPayload) {
  struct Payload {
    int value = 0;
    Payload &operator=(const Payload &) noexcept = default;
    Payload &operator=(Payload &&) = delete;
  };

  weft::SCQ<Payload, 1> queue;
  ASSERT_TRUE(queue.try_enqueue(Payload{42}));
  Payload output;
  ASSERT_TRUE(queue.try_dequeue(output));
  EXPECT_EQ(output.value, 42);
}

TEST(SCQTest, RecyclesSlotsWhenPayloadOperationsThrow) {
  struct Payload {
    bool fail = false;
    Payload() = default;
    explicit Payload(int) { throw std::runtime_error("construction"); }
    Payload &operator=(const Payload &other) {
      if (fail || other.fail) {
        throw std::runtime_error("assignment");
      }
      return *this;
    }
    Payload &operator=(Payload &&other) { return *this = std::as_const(other); }
  };

  weft::SCQ<Payload, 1> queue;
  Payload input;
  Payload output;
  input.fail = true;
  EXPECT_THROW(queue.try_enqueue(input), std::runtime_error);
  EXPECT_THROW(queue.try_enqueue(std::move(input)), std::runtime_error);
  EXPECT_THROW(queue.try_emplace(1), std::runtime_error);
  EXPECT_FALSE(queue.try_dequeue(output));

  ASSERT_TRUE(queue.try_emplace());
  output.fail = true;
  EXPECT_THROW(queue.try_dequeue(output), std::runtime_error);
  EXPECT_FALSE(queue.try_dequeue(output));

  output.fail = false;
  ASSERT_TRUE(queue.try_emplace());
  EXPECT_TRUE(queue.try_dequeue(output));
}

TEST(SCQTest, EmplacesFromMultipleArguments) {
  weft::SCQ<std::pair<int, int>, 2> queue;
  ASSERT_TRUE(queue.try_emplace(12, 34));
  std::pair<int, int> value;
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, std::make_pair(12, 34));
}

TEST(SCQTest, FinalizeKeepsPendingItemsAndRejectsFurtherEnqueues) {
  weft::SCQ<int, 4, true> queue;
  ASSERT_TRUE(queue.try_enqueue(1));
  ASSERT_TRUE(queue.try_enqueue(2));
  queue.finalize();
  queue.finalize();

  // More failures than the number of free slots exercise index recycling.
  for (int attempt = 0; attempt < 8; ++attempt) {
    EXPECT_FALSE(queue.try_enqueue(3));
  }

  int value = -1;
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 1);
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 2);
  EXPECT_FALSE(queue.try_dequeue(value));

  queue.reset_threshold();
  EXPECT_FALSE(queue.try_enqueue(4));
  EXPECT_FALSE(queue.try_dequeue(value));
  EXPECT_EQ(value, 2);
}

TEST(SCQTest, FinalizableQueueRetainsCapacityUntilFullFailureSealsIt) {
  weft::SCQ<int, 2, true> queue;
  int value = -1;

  // Reaching capacity alone is not sealing: drain and refill without an
  // unsuccessful enqueue.
  for (int round = 0; round < 16; ++round) {
    ASSERT_TRUE(queue.try_enqueue(2 * round));
    ASSERT_TRUE(queue.try_enqueue(2 * round + 1));
    ASSERT_TRUE(queue.try_dequeue(value));
    EXPECT_EQ(value, 2 * round);
    ASSERT_TRUE(queue.try_dequeue(value));
    EXPECT_EQ(value, 2 * round + 1);
    EXPECT_FALSE(queue.try_dequeue(value));
  }

  ASSERT_TRUE(queue.try_enqueue(100));
  ASSERT_TRUE(queue.try_enqueue(101));
  EXPECT_FALSE(queue.try_enqueue(102)); // Full seals the segment.
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 100);
  EXPECT_FALSE(queue.try_enqueue(103)); // A freed slot cannot reopen it.
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, 101);
  EXPECT_FALSE(queue.try_dequeue(value));
  queue.reset_threshold();
  EXPECT_FALSE(queue.try_emplace(104));
  EXPECT_FALSE(queue.try_dequeue(value));
}

TEST(SCQTest, ConcurrentHandoffPreservesFIFOOrder) {
  constexpr int rounds = 128;
  weft::SCQ<int, 2> queue;
  ASSERT_TRUE(queue.try_enqueue(0));
  std::barrier phase(2);
  std::array<bool, rounds> removed{};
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
    EXPECT_TRUE(queue.try_enqueue(round + 1));
    phase.arrive_and_wait();
  }
  consumer.join();

  for (int round = 0; round < rounds; ++round) {
    SCOPED_TRACE(round);
    EXPECT_TRUE(removed[round]);
    EXPECT_EQ(values[round], round);
  }
  int value = -1;
  ASSERT_TRUE(queue.try_dequeue(value));
  EXPECT_EQ(value, rounds);
  EXPECT_FALSE(queue.try_dequeue(value));
}

TEST(SCQTest, ConcurrentBatchesDeliverEveryItemExactlyOnce) {
  constexpr int workers = 4;
  constexpr int rounds = 64;
  weft::SCQ<int, workers> queue;
  std::barrier phase(workers);
  std::array<std::thread, workers> threads;
  std::array<std::array<bool, workers>, rounds> inserted{};
  std::array<std::array<bool, workers>, rounds> removed{};
  std::array<std::array<int, workers>, rounds> values{};

  for (int worker = 0; worker < workers; ++worker) {
    threads[worker] = std::thread([&, worker] {
      for (int round = 0; round < rounds; ++round) {
        // Separate full-capacity production and consumption.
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
    std::sort(values[round].begin(), values[round].end());
    for (int worker = 0; worker < workers; ++worker) {
      SCOPED_TRACE(worker);
      EXPECT_TRUE(inserted[round][worker]);
      EXPECT_TRUE(removed[round][worker]);
      EXPECT_EQ(values[round][worker], round * workers + worker);
    }
  }
  int value = -1;
  EXPECT_FALSE(queue.try_dequeue(value));
}

TEST(SCQIndexQueueTest, NonFinalizableEnqueuePublishesOnce) {
  weft::_detail::SCQ_IndexQueue<2> queue;
  queue.enqueue(42);

  std::uint32_t index = 0;
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 42u);
  EXPECT_FALSE(queue.dequeue(index));
}

TEST(SCQIndexQueueTest, FinalizationRejectsFurtherEnqueues) {
  FinalizableIndexQueue queue;
  ASSERT_TRUE(queue.enqueue(0));
  ASSERT_TRUE(queue.enqueue(1));
  queue.finalize();
  queue.finalize(); // Idempotent.

  EXPECT_FALSE(queue.enqueue(2));
  std::uint32_t index = 0;
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 0u);
  EXPECT_FALSE(queue.enqueue(3));
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 1u);
  EXPECT_FALSE(queue.dequeue(index));
  queue.reset_threshold();
  EXPECT_FALSE(queue.enqueue(4));
  EXPECT_FALSE(queue.dequeue(index));
}

TEST(SCQIndexQueueTest, FinalizingEmptyQueueRejectsFirstEnqueue) {
  FinalizableIndexQueue queue;
  queue.finalize();

  std::uint32_t index = 0;
  EXPECT_FALSE(queue.enqueue(0));
  EXPECT_FALSE(queue.dequeue(index));
  queue.reset_threshold();
  EXPECT_FALSE(queue.enqueue(1));
  EXPECT_FALSE(queue.dequeue(index));
}

TEST(SCQIndexQueueTest, FinalizableQueueReusesSlotsAcrossCycleRollover) {
  using Access = weft::_detail::SCQIndexQueueTestAccess<2>;
  weft::_detail::SCQ_IndexQueue<2, true> queue(true, Access::CycleMask - 1);

  std::uint32_t index = Access::NilIndex;
  for (std::uint32_t expected = 0; expected < 2 * Access::Capacity; ++expected) {
    SCOPED_TRACE(expected);
    ASSERT_TRUE(queue.enqueue(expected));
    ASSERT_TRUE(queue.dequeue(index));
    EXPECT_EQ(index, expected);
  }
  EXPECT_FALSE(queue.dequeue(index));

  ASSERT_TRUE(queue.enqueue(42));
  queue.finalize();
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 42u);
  EXPECT_FALSE(queue.enqueue(43));
  EXPECT_FALSE(queue.dequeue(index));
}

TEST(SCQIndexQueueTest, SeededQueueContainsEachIndexExactlyOnce) {
  weft::_detail::SCQ_IndexQueue<4> queue(false);
  std::uint32_t index = 0;
  for (std::uint32_t expected = 0; expected < 4; ++expected) {
    ASSERT_TRUE(queue.dequeue(index));
    EXPECT_EQ(index, expected);
  }
  EXPECT_FALSE(queue.dequeue(index));

  queue.enqueue(3);
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 3u);
}

TEST(SCQIndexQueueTest, RetriesBusySlotsAndSkipsFailedTicketsInFIFOOrder) {
  using Queue = weft::_detail::SCQ_IndexQueue<2>;
  using Access = weft::_detail::SCQIndexQueueTestAccess<2>;
  Queue queue;
  for (std::uint32_t index = 0; index < Access::Capacity; ++index) {
    ASSERT_TRUE(Access::try_enqueue(queue, index));
  }
  ASSERT_FALSE(Access::try_enqueue(queue, 0)); // First slot is still occupied.

  std::uint32_t index = Access::NilIndex;
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 0u);
  queue.enqueue(0); // Must skip the occupied slots before reusing slot zero.

  for (std::uint32_t expected = 1; expected < Access::Capacity; ++expected) {
    ASSERT_TRUE(queue.dequeue(index));
    EXPECT_EQ(index, expected);
  }
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 0u);
  EXPECT_FALSE(queue.dequeue(index));
}

TEST(SCQIndexQueueTest, ExhaustedScanBudgetRecoversAfterThresholdReset) {
  using Queue = weft::_detail::SCQ_IndexQueue<2>;
  using Access = weft::_detail::SCQIndexQueueTestAccess<2>;
  Queue queue;
  for (std::uint32_t index = 0; index < Access::Capacity; ++index) {
    ASSERT_TRUE(Access::try_enqueue(queue, index));
  }
  // Leave more holes than one dequeue is allowed to scan.
  for (std::size_t attempt = 0; attempt < Access::Threshold + 2; ++attempt) {
    ASSERT_FALSE(Access::try_enqueue(queue, 0));
  }

  std::uint32_t index = Access::NilIndex;
  for (std::uint32_t expected = 0; expected < Access::Capacity; ++expected) {
    ASSERT_TRUE(queue.dequeue(index));
    EXPECT_EQ(index, expected);
  }
  ASSERT_TRUE(Access::try_enqueue(queue, 7));
  EXPECT_FALSE(queue.dequeue(index));
  EXPECT_FALSE(queue.dequeue(index));

  queue.reset_threshold();
  ASSERT_TRUE(queue.dequeue(index));
  EXPECT_EQ(index, 7u);
  EXPECT_FALSE(queue.dequeue(index));
}

TEST(SCQIndexQueueTest, EnqueuesAndDequeuesAcrossPackedCycleRollover) {
  using Queue = weft::_detail::SCQ_IndexQueue<2>;
  using Access = weft::_detail::SCQIndexQueueTestAccess<2>;
  Queue queue(true, Access::CycleMask - 1);

  std::uint32_t index = Access::NilIndex;
  for (std::uint32_t expected = 0; expected < 2 * Access::Capacity; ++expected) {
    SCOPED_TRACE(expected);
    ASSERT_TRUE(Access::try_enqueue(queue, expected));
    ASSERT_TRUE(queue.dequeue(index));
    EXPECT_EQ(index, expected);
  }
  EXPECT_FALSE(queue.dequeue(index));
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
