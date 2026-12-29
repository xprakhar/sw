#ifndef WEFT_MPMC_QUEUE_HXX
#define WEFT_MPMC_QUEUE_HXX

#include "detail/mpmc_queue_impl.hxx"

namespace weft {

// Public bounded MPMC queue. Segment finalization is an implementation
// detail of umpmc_queue, not a public configuration option.
template <typename T, std::uint64_t Size>
using mpmc_queue = detail::mpmc_queue<T, Size, false>;

} // namespace weft

#endif // WEFT_MPMC_QUEUE_HXX
