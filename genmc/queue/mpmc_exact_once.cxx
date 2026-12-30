// Two producers, two consumers; a racing pop may legitimately see Empty.
// GenMC tier: extended
#include "../../include/weft/queue/mpmc_queue.hxx"
#include <assert.h>
#include <pthread.h>
#include <stdlib.h>

namespace {
using Queue = weft::mpmc_queue<int, 4>;
struct Producer { Queue *queue; int value; };
struct Consumer { Queue *queue; int value = -1; bool popped = false; };

void *produce(void *arg) {
  auto &p = *static_cast<Producer *>(arg);
  const bool ok = p.queue->push(p.value);
  assert(ok);
  return nullptr;
}
void *consume(void *arg) {
  auto &c = *static_cast<Consumer *>(arg);
  c.popped = c.queue->pop(c.value);
  if (!c.popped) assert(c.value == -1);
  return nullptr;
}
void record(int value, unsigned &seen) {
  assert(value == 1 || value == 2);
  const unsigned bit = 1u << static_cast<unsigned>(value);
  assert(!(seen & bit));
  seen |= bit;
}
}

int main() {
  Queue q;
  Producer a{&q, 1}, b{&q, 2};
  Consumer x{&q}, y{&q};
  pthread_t pa, pb, cx, cy;
  if (pthread_create(&pa, nullptr, produce, &a) ||
      pthread_create(&pb, nullptr, produce, &b) ||
      pthread_create(&cx, nullptr, consume, &x) ||
      pthread_create(&cy, nullptr, consume, &y)) abort();
  if (pthread_join(pa, nullptr) || pthread_join(pb, nullptr) ||
      pthread_join(cx, nullptr) || pthread_join(cy, nullptr)) abort();
  unsigned seen = 0;
  if (x.popped) record(x.value, seen);
  if (y.popped) record(y.value, seen);
  int out = -1;
  if (q.pop(out)) record(out, seen);
  if (q.pop(out)) record(out, seen);
  assert(seen == 6);
  const bool extra = q.pop(out);
  assert(!extra);
}
