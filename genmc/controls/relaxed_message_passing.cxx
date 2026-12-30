// Expected assertion violation under RC11; this is not a Weft queue test.
// GenMC expected assertion: observed == 42
#include <atomic>
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

namespace {
std::atomic<int> data{0}, ready{0};
void *produce(void *) {
  data.store(42, std::memory_order_relaxed);
  ready.store(1, std::memory_order_relaxed);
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
