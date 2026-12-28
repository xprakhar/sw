// Run this check with ../run-local.sh from this directory.
#include "../../include/weft/queue/mpmc_queue.hxx"

#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

namespace {

constexpr int payload = 42;

struct TestState {
  weft::mpmc_queue<int, 64, false> queue;
  bool consumed = false;
};

void *producer(void *arg) {
  auto &state = *static_cast<TestState *>(arg);
  [[maybe_unused]] const bool pushed = state.queue.push(payload);
  assert(pushed);
  return nullptr;
}

void *consumer(void *arg) {
  auto &state = *static_cast<TestState *>(arg);
  int value;
  state.consumed = state.queue.pop(value);
  if (state.consumed) {
    assert(value == payload);
  }
  return nullptr;
}

} // namespace

int main() {
  TestState state;
  pthread_t producer_thread, consumer_thread;

  if (pthread_create(&producer_thread, nullptr, producer, &state) != 0 ||
      pthread_create(&consumer_thread, nullptr, consumer, &state) != 0) {
    abort();
  }
  if (pthread_join(producer_thread, nullptr) != 0 ||
      pthread_join(consumer_thread, nullptr) != 0) {
    abort();
  }

  int value;
  // The racing pop may see an empty queue. After both joins the item must
  // still be available in that case, and it must be delivered only once.
  if (!state.consumed) {
    [[maybe_unused]] const bool popped = state.queue.pop(value);
    assert(popped);
    assert(value == payload);
  }
  [[maybe_unused]] const bool extra = state.queue.pop(value);
  assert(!extra);
}
