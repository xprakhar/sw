#ifndef WEFT_CACHE_REMAP_HXX
#define WEFT_CACHE_REMAP_HXX

#include <bit>
#include <cstddef>
#include <new>

namespace weft {

// The target's recommended separation for independently written objects.
// Use consistent CPU tuning flags across translation units sharing a layout.
inline constexpr std::size_t CacheLineBytes = [] {
#if defined(__cpp_lib_hardware_interference_size)
  constexpr auto spacing = std::hardware_destructive_interference_size;
  if constexpr (std::has_single_bit(spacing)) {
    return spacing;
  }
#endif
  return std::size_t{64};
}();

// Map a logical ticket to a physical slot in a power-of-two ring. Align the
// backing array to LineBytes so that each row occupies one cache line.
template <typename T, std::size_t Capacity,
          std::size_t LineBytes = CacheLineBytes>
struct CacheRemap {
  static_assert(std::has_single_bit(Capacity),
                "Expected power-of-two capacity");
  static_assert(std::has_single_bit(LineBytes),
                "Expected power-of-two line size");

  static constexpr std::size_t line_bytes = LineBytes;

  static constexpr std::size_t remap(std::size_t ticket) noexcept {
    const auto slot = ticket & (Capacity - 1);
    constexpr auto perLine = LineBytes / sizeof(T);
    // Keep ordinary ring indexing for straddling elements, one element per
    // line, or a ring that fits in a single line.
    if constexpr (LineBytes % sizeof(T) != 0 || perLine <= 1 ||
                  Capacity <= perLine) {
      return slot;
    } else {
      // Visit the same offset in every line before advancing the offset.
      constexpr auto lines = Capacity / perLine;
      return (slot % lines) * perLine + slot / lines;
    }
  }
};

} // namespace weft

#endif // WEFT_CACHE_REMAP_HXX