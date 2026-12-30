#include <weft/greet.hxx>
#include <weft/queue/umpmc_queue.hxx>
#include <weft/queue/mpmc_queue.hxx>
#include <weft/utils/cache_remap.hxx>

template <template <typename, std::uint64_t, bool...> class Queue>
concept ExposesFinalizableParameter = requires { typename Queue<int, 4, true>; };
static_assert(!ExposesFinalizableParameter<weft::mpmc_queue>);

static_assert(weft::CacheRemap<char, 128, 64>::remap(1) == 64);

int main() {
  weft::mpmc_queue<int, 2> bounded;
  int value = 0;
  if (!bounded.push(42) || !bounded.pop(value) || value != 42) {
    return 1;
  }

  weft::umpmc_queue<int, 2> linked;
  linked.push(7);
  if (!linked.pop(value) || value != 7) {
    return 1;
  }

  greet("package smoke test");
}
