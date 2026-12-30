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

#include <weft/queue/mpmc_queue.hxx>
#include <weft/utils/scope_guard.hxx>

namespace weft {

class test_access {
public:
  template <std::size_t Size, bool Finalizable>
  using IndexQueue =
      typename mpmc_queue<int, Size, Finalizable>::template internal_queue<
          Finalizable>;

  template <std::size_t Size, bool Finalizable>
  static auto &active_indices(mpmc_queue<int, Size, Finalizable> &queue) {
    return queue.aq_;
  }
};

} // namespace weft

namespace {

using IndexQueue = weft::test_access::IndexQueue<2, false>;
using FinalizableIndexQueue = weft::test_access::IndexQueue<2, true>;

// Explicit instantiation permits access to private members without weakening
// the production header's access controls. Use these only to seed states that
// would otherwise require concurrent races or billions of operations.
template <typename Tag, auto Member> struct TestMember {
  friend typename Tag::Pointer test_member(Tag) { return Member; }
};

template <bool Finalizable> struct Head {
  using Queue = weft::test_access::IndexQueue<2, Finalizable>;
  using Pointer = weft::Atom<std::uint64_t> Queue::*;
  friend Pointer test_member(Head);
};
template <bool Finalizable> struct Tail {
  using Queue = weft::test_access::IndexQueue<2, Finalizable>;
  using Pointer = weft::Atom<std::uint64_t> Queue::*;
  friend Pointer test_member(Tail);
};
template <bool Finalizable> struct Buffer {
  using Queue = weft::test_access::IndexQueue<2, Finalizable>;
  using Cells = weft::Array<weft::Atom<std::uint64_t>, Queue::INTERNAL_SIZE>;
  using Pointer = Cells Queue::*;
  friend Pointer test_member(Buffer);
};
struct Catchup {
  using Pointer = void (FinalizableIndexQueue::*)(std::uint64_t, std::uint64_t);
  friend Pointer test_member(Catchup);
};

template struct TestMember<Head<false>, &IndexQueue::head_>;
template struct TestMember<Head<true>, &FinalizableIndexQueue::head_>;
template struct TestMember<Tail<false>, &IndexQueue::tail_>;
template struct TestMember<Tail<true>, &FinalizableIndexQueue::tail_>;
template struct TestMember<Buffer<false>, &IndexQueue::buffer_>;
template struct TestMember<Buffer<true>, &FinalizableIndexQueue::buffer_>;
template struct TestMember<Catchup, &FinalizableIndexQueue::catchup>;

template <bool Finalizable>
void seed_before_cycle_rollover(
    weft::test_access::IndexQueue<2, Finalizable> &queue) {
  using Queue = weft::test_access::IndexQueue<2, Finalizable>;
  const auto first_ticket =
      std::uint64_t{Queue::CYCLE_MASK} * Queue::INTERNAL_SIZE;
  (queue.*test_member(Head<Finalizable>{})).store(first_ticket);
  (queue.*test_member(Tail<Finalizable>{})).store(first_ticket);
  for (auto &cell : queue.*test_member(Buffer<Finalizable>{})) {
    // An empty queue starts with safe NIL cells in cycle zero.
    cell.fetch_or(std::uint64_t{Queue::CYCLE_MASK - 1} << 32);
  }
}

template <typename Callback>
concept CanMakeScopeGuard = requires(Callback &&callback) {
  weft::make_scope_guard(std::forward<Callback>(callback));
};

// This translation unit includes SCQ before scope_guard.
static_assert(!CanMakeScopeGuard<decltype([] {})>);
static_assert(CanMakeScopeGuard<decltype([]() noexcept {})>);

template <typename Q>
concept FinalizableQueue = requires(Q &queue) {
  { queue.finalize() } noexcept -> std::same_as<void>;
};

template <typename Q>
concept ThresholdResettable = requires(Q &queue) {
  { queue.reset_threshold() } noexcept -> std::same_as<void>;
};

template <typename Q>
concept IndexQueueAPI = requires(Q &queue, std::uint32_t &index) {
  { queue.push(index) } noexcept -> std::same_as<bool>;
  { queue.pop(index) } noexcept -> std::same_as<bool>;
  { queue.reset_threshold() } noexcept -> std::same_as<void>;
};

template <typename Q>
concept IntSCQAPI = requires(Q &queue, const int &input, int &output) {
  { queue.push(input) } noexcept -> std::same_as<bool>;
  { queue.push(1) } noexcept -> std::same_as<bool>;
  { queue.emplace(1) } noexcept -> std::same_as<bool>;
  { queue.pop(output) } noexcept -> std::same_as<bool>;
};

static_assert(IndexQueueAPI<IndexQueue>);
static_assert(IndexQueueAPI<FinalizableIndexQueue>);
static_assert(!FinalizableQueue<IndexQueue>);
static_assert(FinalizableQueue<FinalizableIndexQueue>);

static_assert(IntSCQAPI<weft::mpmc_queue<int, 4>>);
static_assert(IntSCQAPI<weft::mpmc_queue<int, 4, true>>);
static_assert(!FinalizableQueue<weft::mpmc_queue<int, 4>>);
static_assert(!FinalizableQueue<weft::mpmc_queue<int, 4, true>>);
static_assert(!ThresholdResettable<weft::mpmc_queue<int, 4>>);
static_assert(ThresholdResettable<weft::mpmc_queue<int, 4, true>>);

TEST(SCQTest, EmptyDequeueLeavesOutputUnchanged) {
  weft::mpmc_queue<int, 4> queue;
  int value = 42;

  EXPECT_FALSE(queue.pop(value));
  EXPECT_EQ(value, 42);
  weft::test_access::active_indices(queue).reset_threshold();
  for (int attempt = 0; attempt < 16; ++attempt) {
    EXPECT_FALSE(queue.pop(value));
    EXPECT_EQ(value, 42);
  }

  ASSERT_TRUE(queue.push(7));
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, 7);
}

TEST(SCQTest, FullQueueRejectsOverflowAndCanBeRefilled) {
  weft::mpmc_queue<int, 4> queue;
  for (int round = 0; round < 256; ++round) {
    SCOPED_TRACE(round);
    for (int i = 0; i < 4; ++i) {
      ASSERT_TRUE(queue.push(round * 4 + i));
    }
    EXPECT_FALSE(queue.push(-1));
    int value = -1;
    for (int i = 0; i < 4; ++i) {
      ASSERT_TRUE(queue.pop(value));
      EXPECT_EQ(value, round * 4 + i);
    }
    EXPECT_FALSE(queue.pop(value));
  }
}

TEST(SCQTest, CapacityOneReusesItsSlotAcrossCycles) {
  weft::mpmc_queue<int, 1> queue;
  for (int i = 0; i < 64; ++i) {
    SCOPED_TRACE(i);
    ASSERT_TRUE(queue.push(i));
    int value = -1;
    ASSERT_TRUE(queue.pop(value));
    EXPECT_EQ(value, i);
    EXPECT_FALSE(queue.pop(value));
    EXPECT_EQ(value, i);
  }
}

TEST(SCQTest, MatchesFIFOModelAcrossMixedOperations) {
  constexpr std::size_t capacity = 8;
  weft::mpmc_queue<int, capacity> queue;
  std::deque<int> expected;
  std::mt19937 random(0x5C0);

  for (int step = 0; step < 2048; ++step) {
    SCOPED_TRACE(step);
    // Fill all slots, but leave overflow to its own test.
    if (expected.size() < capacity && (random() & 1u) != 0) {
      ASSERT_TRUE(queue.push(step));
      expected.push_back(step);
    } else {
      int value = -1;
      if (expected.empty()) {
        EXPECT_FALSE(queue.pop(value));
        EXPECT_EQ(value, -1);
      } else {
        ASSERT_TRUE(queue.pop(value));
        EXPECT_EQ(value, expected.front());
        expected.pop_front();
      }
    }
  }

  for (int item : expected) {
    int value = -1;
    ASSERT_TRUE(queue.pop(value));
    EXPECT_EQ(value, item);
  }
  int value = -1;
  EXPECT_FALSE(queue.pop(value));
}

TEST(SCQTest, SupportsCopyAndMoveEnqueue) {
  weft::mpmc_queue<int, 2> copies;
  const int input = 41;
  ASSERT_TRUE(copies.push(input));
  int number = -1;
  ASSERT_TRUE(copies.pop(number));
  EXPECT_EQ(number, input);

  weft::mpmc_queue<std::unique_ptr<int>, 2> moves;
  auto owned = std::make_unique<int>(42);
  const int *address = owned.get();
  ASSERT_TRUE(moves.push(std::move(owned)));
  EXPECT_EQ(owned, nullptr);
  ASSERT_TRUE(moves.push(std::make_unique<int>(43)));

  ASSERT_TRUE(moves.pop(owned));
  EXPECT_EQ(owned.get(), address);
  ASSERT_TRUE(moves.pop(owned));
  ASSERT_NE(owned, nullptr);
  EXPECT_EQ(*owned, 43);
}

TEST(SCQTest, EnqueueAssignsWithoutCopyOrMoveConstruction) {
  struct AssignOnly {
    int value = 0;

    AssignOnly() = default;
    AssignOnly(const AssignOnly &) {
      ADD_FAILURE() << "Unexpected copy construction";
    }
    AssignOnly(AssignOnly &&) {
      ADD_FAILURE() << "Unexpected move construction";
    }
    AssignOnly &operator=(const AssignOnly &) noexcept = default;
    AssignOnly &operator=(AssignOnly &&other) noexcept {
      value = std::exchange(other.value, 0);
      return *this;
    }
  };

  weft::mpmc_queue<AssignOnly, 2> queue;
  AssignOnly item;
  item.value = 7;
  ASSERT_TRUE(queue.push(item));
  EXPECT_EQ(item.value, 7);
  item.value = 8;
  ASSERT_TRUE(queue.push(std::move(item)));
  EXPECT_EQ(item.value, 0);

  ASSERT_TRUE(queue.pop(item));
  EXPECT_EQ(item.value, 7);
  ASSERT_TRUE(queue.pop(item));
  EXPECT_EQ(item.value, 8);
}

TEST(SCQTest, DequeuesCopyOnlyPayload) {
  struct Payload {
    int value = 0;
    Payload() = default;
    explicit Payload(int v) : value(v) {}
    Payload(const Payload &) = default;
    Payload &operator=(const Payload &) noexcept = default;
    Payload &operator=(Payload &&) = delete;
  };

  weft::mpmc_queue<Payload, 1> queue;
  ASSERT_TRUE(queue.push(Payload{42}));
  Payload output;
  ASSERT_TRUE(queue.pop(output));
  EXPECT_EQ(output.value, 42);
}

TEST(SCQTest, RecyclesSlotsWhenPayloadOperationsThrow) {
  struct Payload {
    bool fail = false;
    Payload() = default;
    Payload(const Payload &) = default;
    explicit Payload(int) { throw std::runtime_error("construction"); }
    Payload &operator=(const Payload &other) {
      if (fail || other.fail) {
        throw std::runtime_error("assignment");
      }
      return *this;
    }
    Payload &operator=(Payload &&other) { return *this = std::as_const(other); }
  };

  weft::mpmc_queue<Payload, 1> queue;
  Payload input;
  Payload output;
  input.fail = true;
  EXPECT_THROW((void)queue.push(input), std::runtime_error);
  EXPECT_THROW((void)queue.push(std::move(input)), std::runtime_error);
  EXPECT_THROW((void)queue.emplace(1), std::runtime_error);
  EXPECT_FALSE(queue.pop(output));

  ASSERT_TRUE(queue.emplace());
  output.fail = true;
  EXPECT_THROW((void)queue.pop(output), std::runtime_error);
  EXPECT_FALSE(queue.pop(output));

  output.fail = false;
  ASSERT_TRUE(queue.emplace());
  EXPECT_TRUE(queue.pop(output));
}

TEST(SCQTest, EmplacesFromMultipleArguments) {
  weft::mpmc_queue<std::pair<int, int>, 2> queue;
  ASSERT_TRUE(queue.emplace(12, 34));
  std::pair<int, int> value;
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, std::make_pair(12, 34));
}

TEST(SCQTest, FinalizeKeepsPendingItemsAndRejectsFurtherEnqueues) {
  weft::mpmc_queue<int, 4, true> queue;
  ASSERT_TRUE(queue.push(1));
  ASSERT_TRUE(queue.push(2));
  auto &indices = weft::test_access::active_indices(queue);
  indices.finalize();
  indices.finalize();

  // More failures than the number of free slots exercise index recycling.
  for (int attempt = 0; attempt < 8; ++attempt) {
    EXPECT_FALSE(queue.push(3));
  }

  int value = -1;
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, 1);
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, 2);
  EXPECT_FALSE(queue.pop(value));

  queue.reset_threshold();
  EXPECT_FALSE(queue.push(4));
  EXPECT_FALSE(queue.pop(value));
  EXPECT_EQ(value, 2);
}

TEST(SCQTest, FinalizableQueueRetainsCapacityUntilFullFailureSealsIt) {
  weft::mpmc_queue<int, 2, true> queue;
  int value = -1;

  // Reaching capacity alone is not sealing: drain and refill without an
  // unsuccessful push.
  for (int round = 0; round < 16; ++round) {
    ASSERT_TRUE(queue.push(2 * round));
    ASSERT_TRUE(queue.push(2 * round + 1));
    ASSERT_TRUE(queue.pop(value));
    EXPECT_EQ(value, 2 * round);
    ASSERT_TRUE(queue.pop(value));
    EXPECT_EQ(value, 2 * round + 1);
    EXPECT_FALSE(queue.pop(value));
  }

  ASSERT_TRUE(queue.push(100));
  ASSERT_TRUE(queue.push(101));
  EXPECT_FALSE(queue.push(102)); // Full seals the segment.
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, 100);
  EXPECT_FALSE(queue.push(103)); // A freed slot cannot reopen it.
  ASSERT_TRUE(queue.pop(value));
  EXPECT_EQ(value, 101);
  EXPECT_FALSE(queue.pop(value));
  queue.reset_threshold();
  EXPECT_FALSE(queue.emplace(104));
  EXPECT_FALSE(queue.pop(value));
}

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

TEST(SCQIndexQueueTest, NonFinalizableEnqueuePublishesOnce) {
  IndexQueue queue;
  ASSERT_TRUE(queue.push(42));

  std::uint32_t index = 0;
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 42u);
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQIndexQueueTest, FinalizationRejectsFurtherEnqueues) {
  FinalizableIndexQueue queue;
  ASSERT_TRUE(queue.push(0));
  ASSERT_TRUE(queue.push(1));
  queue.finalize();
  queue.finalize(); // Idempotent.

  EXPECT_FALSE(queue.push(2));
  std::uint32_t index = 0;
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 0u);
  EXPECT_FALSE(queue.push(3));
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 1u);
  EXPECT_FALSE(queue.pop(index));
  queue.reset_threshold();
  EXPECT_FALSE(queue.push(4));
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQIndexQueueTest, FinalizingEmptyQueueRejectsFirstEnqueue) {
  FinalizableIndexQueue queue;
  queue.finalize();

  std::uint32_t index = 0;
  EXPECT_FALSE(queue.push(0));
  EXPECT_FALSE(queue.pop(index));
  queue.reset_threshold();
  EXPECT_FALSE(queue.push(1));
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQIndexQueueTest, FinalizableQueueReusesSlotsAcrossCycleRollover) {
  FinalizableIndexQueue queue;
  seed_before_cycle_rollover<true>(queue);

  std::uint32_t index = IndexQueue::NIL_VAL;
  for (std::uint32_t expected = 0; expected < 2 * IndexQueue::INTERNAL_SIZE;
       ++expected) {
    SCOPED_TRACE(expected);
    ASSERT_TRUE(queue.push(expected));
    ASSERT_TRUE(queue.pop(index));
    EXPECT_EQ(index, expected);
  }
  EXPECT_FALSE(queue.pop(index));

  ASSERT_TRUE(queue.push(42));
  queue.finalize();
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 42u);
  EXPECT_FALSE(queue.push(43));
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQIndexQueueTest, SeededQueueContainsEachIndexExactlyOnce) {
  weft::test_access::IndexQueue<4, false> queue(false);
  std::uint32_t index = 0;
  for (std::uint32_t expected = 0; expected < 4; ++expected) {
    ASSERT_TRUE(queue.pop(index));
    EXPECT_EQ(index, expected);
  }
  EXPECT_FALSE(queue.pop(index));

  ASSERT_TRUE(queue.push(3));
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 3u);
}

TEST(SCQIndexQueueTest, RetriesBusySlotsAndSkipsFailedTicketsInFIFOOrder) {
  IndexQueue queue;
  for (std::uint32_t index = 0; index < IndexQueue::INTERNAL_SIZE; ++index) {
    ASSERT_TRUE(queue.push(index));
  }
  // Slot zero is still occupied when the next ticket wraps to it.

  std::uint32_t index = IndexQueue::NIL_VAL;
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 0u);
  // Leave the next ticket on an occupied cell so push must retry.
  (queue.*test_member(Tail<false>{})).fetch_add(1);
  ASSERT_TRUE(queue.push(0));

  for (std::uint32_t expected = 1; expected < IndexQueue::INTERNAL_SIZE; ++expected) {
    ASSERT_TRUE(queue.pop(index));
    EXPECT_EQ(index, expected);
  }
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 0u);
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQIndexQueueTest, ExhaustedScanBudgetRecoversAfterThresholdReset) {
  IndexQueue queue;
  for (std::uint32_t index = 0; index < IndexQueue::INTERNAL_SIZE; ++index) {
    ASSERT_TRUE(queue.push(index));
  }
  // Leave more holes than one dequeue is allowed to scan.
  (queue.*test_member(Tail<false>{})).fetch_add(IndexQueue::DEQ_BUDGET + 2);

  std::uint32_t index = IndexQueue::NIL_VAL;
  for (std::uint32_t expected = 0; expected < IndexQueue::INTERNAL_SIZE; ++expected) {
    ASSERT_TRUE(queue.pop(index));
    EXPECT_EQ(index, expected);
  }
  ASSERT_TRUE(queue.push(7));
  EXPECT_FALSE(queue.pop(index));
  EXPECT_FALSE(queue.pop(index));

  queue.reset_threshold();
  ASSERT_TRUE(queue.pop(index));
  EXPECT_EQ(index, 7u);
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQIndexQueueTest, EnqueuesAndDequeuesAcrossPackedCycleRollover) {
  IndexQueue queue;
  seed_before_cycle_rollover<false>(queue);

  std::uint32_t index = IndexQueue::NIL_VAL;
  for (std::uint32_t expected = 0; expected < 2 * IndexQueue::INTERNAL_SIZE;
       ++expected) {
    SCOPED_TRACE(expected);
    ASSERT_TRUE(queue.push(expected));
    ASSERT_TRUE(queue.pop(index));
    EXPECT_EQ(index, expected);
  }
  EXPECT_FALSE(queue.pop(index));
}

TEST(SCQTicketsTest, CatchupPreservesAConcurrentFinalize) {
  FinalizableIndexQueue queue;
  auto &head = queue.*test_member(Head<true>{});
  auto &tail = queue.*test_member(Tail<true>{});
  const auto next_head = head.fetch_add(1) + 1;
  const auto observed_tail = tail.load();

  queue.finalize();
  (queue.*test_member(Catchup{}))(observed_tail, next_head);
  EXPECT_EQ(tail.load(), FinalizableIndexQueue::FINALIZE_BIT | next_head);
  EXPECT_EQ(tail.fetch_add(1), FinalizableIndexQueue::FINALIZE_BIT | next_head);
}

TEST(SCQTicketsTest, StaleCatchupDoesNotRewindAnAdvancedTail) {
  FinalizableIndexQueue queue;
  auto &head = queue.*test_member(Head<true>{});
  auto &tail = queue.*test_member(Tail<true>{});
  const auto next_head = head.fetch_add(1) + 1;
  const auto observed_tail = tail.load();

  // A producer can advance tail between the dequeuer's load and catch-up CAS.
  EXPECT_EQ(tail.fetch_add(1), observed_tail);
  EXPECT_EQ(tail.fetch_add(1), observed_tail + 1);
  (queue.*test_member(Catchup{}))(observed_tail, next_head);
  EXPECT_EQ(tail.load(), observed_tail + 2);
}

} // namespace
