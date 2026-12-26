#include <weft/greet.hxx>
#include <weft/queue/lscq.hxx>
#include <weft/queue/scq.hxx>
#include <weft/utils/cache_remap.hxx>

static_assert(weft::CacheRemap<char, 128, 64>::remap(1) == 64);

int main() {
  weft::SCQ<int, 2> bounded;
  int value = 0;
  if (!bounded.try_enqueue(42) || !bounded.try_dequeue(value) || value != 42) {
    return 1;
  }

  weft::LSCQ<int, 2> linked;
  linked.enqueue(7);
  if (!linked.try_dequeue(value) || value != 7) {
    return 1;
  }

  greet("package smoke test");
}
