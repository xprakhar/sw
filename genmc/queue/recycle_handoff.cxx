// A full queue makes successful concurrent push depend on slot recycling.
#include "../../include/weft/queue/mpmc_queue.hxx"
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

namespace {
struct State {
  weft::mpmc_queue<int, 2> queue;
  bool pushed = false;
};
void *produce(void *arg) {
  auto &s = *static_cast<State *>(arg);
  s.pushed = s.queue.push(3);
  return nullptr;
}
void *consume(void *arg) {
  auto &s = *static_cast<State *>(arg);
  int out = -1;
  const bool ok = s.queue.pop(out);
  assert(ok && out == 1);
  return nullptr;
}
}

int main() {
  State s;
  const bool first = s.queue.push(1);
  const bool second = s.queue.push(2);
  assert(first && second);
  pthread_t p, c;
  if (pthread_create(&p, nullptr, produce, &s) ||
      pthread_create(&c, nullptr, consume, &s)) abort();
  if (pthread_join(p, nullptr) || pthread_join(c, nullptr)) abort();
  int out = -1;
  const bool remaining = s.queue.pop(out);
  assert(remaining && out == 2);
  const bool recycled = s.queue.pop(out);
  assert(recycled == s.pushed);
  if (recycled) assert(out == 3);
  const bool extra = s.queue.pop(out);
  assert(!extra);
}
