#ifndef WEFT_TYPE_ALIAS_HXX
#define WEFT_TYPE_ALIAS_HXX

#include <array>
#include <atomic>
#include <cstddef>

namespace weft {

template <typename T> using Atom = std::atomic<T>;
template <typename U, std::size_t S> using Array = std::array<U, S>;
} // namespace weft

#endif // WEFT_TYPE_ALIAS_HXX