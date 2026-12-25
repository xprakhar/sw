#include <weft/cache_remap.hxx>
#include <weft/greet.hxx>

#if __has_include(<queue.hxx>) || __has_include(<queue/scq.hxx>) ||              \
    __has_include(<queue/lscq.hxx>) || __has_include(<scq.hxx>) ||                \
    __has_include(<lscq.hxx>) || __has_include(<weft/queue/scq.hxx>) ||          \
    __has_include(<weft/queue/lscq.hxx>) || __has_include(<weft/scq.hxx>) ||     \
    __has_include(<weft/lscq.hxx>)
#error "Internal queue headers must not be exported"
#endif

static_assert(weft::CacheRemap<char, 128, 64>::remap(1) == 64);

int main() {
  greet("package smoke test");
}
