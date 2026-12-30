// The legacy package and renamed package expose the same cache-remap utility.
#if __has_include(<weft/utils/cache_remap.hxx>)
#include <weft/utils/cache_remap.hxx>
namespace impl = weft;
#else
#include <cache_remap.hxx>
namespace impl = sw;
#endif

#include <benchmark/benchmark.h>

#include <cstddef>
#include <cstdint>

namespace {
template <std::size_t Capacity>
void BM_CacheRemap(benchmark::State &state) {
  using Mapping = impl::CacheRemap<std::uint64_t, Capacity, 64>;
  std::size_t ticket = 0;
  for (auto _ : state) {
    benchmark::DoNotOptimize(ticket);
    const auto slot = Mapping::remap(ticket++);
    benchmark::DoNotOptimize(slot);
  }
  state.SetItemsProcessed(state.iterations());
}
BENCHMARK_TEMPLATE(BM_CacheRemap, 1024);
BENCHMARK_TEMPLATE(BM_CacheRemap, 65536);
} // namespace
