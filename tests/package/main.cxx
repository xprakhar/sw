#include <cache_remap.hxx>
#include <greet.hxx>

#if __has_include(<queue.hxx>)
#error "Internal queue header must not be exported"
#endif

static_assert(sw::CacheRemap<char, 128, 64>::remap(1) == 64);

int main() {
  greet("package smoke test");
}
