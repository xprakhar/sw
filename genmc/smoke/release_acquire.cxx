// Positive RC11 control: release/acquire publishes the producer's payload.
// This is a harness sanity check, not a Weft queue test.
#include <atomic>
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

namespace {
std::atomic<int> data{0}, ready{0};
void *produce(void *) {
  data.store(42, std::memory_order_relaxed);
  ready.store(1, std::memory_order_release);
  return nullptr;
}
void *consume(void *) {
  if (ready.load(std::memory_order_acquire) == 1) {
    const int observed = data.load(std::memory_order_relaxed);
    assert(observed == 42);
  }
  return nullptr;
}
}
int main() {
  pthread_t p, c;
  if (pthread_create(&p, nullptr, produce, nullptr) ||
      pthread_create(&c, nullptr, consume, nullptr)) abort();
  if (pthread_join(p, nullptr) || pthread_join(c, nullptr)) abort();
}
