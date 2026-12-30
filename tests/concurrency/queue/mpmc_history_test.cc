#include <gtest/gtest.h>
#include <weft/queue/mpmc_queue.hxx>
#include <array>
#include <atomic>
#include <barrier>
#include <deque>
#include <thread>
#include <vector>

namespace {
struct Operation {
  unsigned begin = 0, end = 0;
  bool push = false, ok = false;
  int value = -1;
};

// Exhaustively search sequential histories respecting every real-time edge.
// Capacity exceeds the total number of producers, so Full is forbidden here.
bool linearizable(const std::vector<Operation> &history, unsigned used,
                  const std::deque<int> &state) {
  if (used == ((1u << history.size()) - 1u)) return true;
  for (unsigned i = 0; i < history.size(); ++i) {
    if (used & (1u << i)) continue;
    bool eligible = true;
    for (unsigned j = 0; j < history.size(); ++j)
      if (!(used & (1u << j)) && history[j].end < history[i].begin)
        eligible = false;
    if (!eligible) continue;
    auto next = state;
    const auto &op = history[i];
    if (op.push) {
      if (!op.ok) continue;
      next.push_back(op.value);
    } else if (op.ok) {
      if (next.empty() || next.front() != op.value) continue;
      next.pop_front();
    } else if (!next.empty()) {
      continue;
    }
    if (linearizable(history, used | (1u << i), next)) return true;
  }
  return false;
}

TEST(MPMCShortHistory, RejectsIllegalSequentialHistories) {
  EXPECT_FALSE(linearizable({{0, 1, true, true, 1},
                             {2, 3, false, false, -1}}, 0, {}));
  EXPECT_FALSE(linearizable({{0, 1, true, true, 1},
                             {2, 3, true, true, 2},
                             {4, 5, false, true, 2}}, 0, {}));
  EXPECT_TRUE(linearizable({{0, 3, true, true, 1},
                            {1, 2, false, false, -1},
                            {4, 5, false, true, 1}}, 0, {}));
}

TEST(MPMCShortHistory, ConcurrentOperationsHaveASequentialWitness) {
  for (unsigned trial = 0; trial < 64; ++trial) {
    SCOPED_TRACE(trial);
    weft::mpmc_queue<int, 4> queue;
    std::atomic<unsigned> clock{0};
    std::barrier start(4);
    std::vector<Operation> history(7);
    auto invoke = [&](Operation &op) {
      op.begin = clock.fetch_add(1, std::memory_order_relaxed);
      op.ok = op.push ? queue.push(op.value) : queue.pop(op.value);
      op.end = clock.fetch_add(1, std::memory_order_relaxed);
    };
    history[0].push = history[1].push = true;
    history[0].value = 1;
    history[1].value = 2;
    std::array<std::thread, 4> threads;
    for (unsigned i = 0; i < threads.size(); ++i)
      threads[i] = std::thread([&, i] {
        start.arrive_and_wait();
        invoke(history[i]);
      });
    for (auto &thread : threads) thread.join();
    // Drain in real time, and check that no published item disappeared.
    for (unsigned i = 4; i < history.size(); ++i) invoke(history[i]);
    EXPECT_FALSE(history.back().ok);
    EXPECT_TRUE(linearizable(history, 0, {}));
  }
}
} // namespace
