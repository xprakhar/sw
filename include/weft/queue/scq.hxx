#ifndef WEFT_SCQ_HXX
#define WEFT_SCQ_HXX

#include <weft/utils/cache_remap.hxx>

#if __cplusplus >= 201703L
#define WEFT_REQUIRE_NOEXCEPT_IN_CPP17
#endif
#include <weft/utils/scope_guard.hxx>

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <utility>

namespace weft {

namespace _detail {

// Owns ticket reservations and the finalized bit carried by the tail counter.
class SCQ_Tickets {
public:
  static constexpr std::uint64_t FinalizeBit = std::uint64_t{1} << 63;
  static constexpr std::uint64_t TailMask = FinalizeBit - 1;

  constexpr SCQ_Tickets(std::uint64_t firstHead,
                        std::uint64_t firstTail) noexcept
      : head(firstHead), tail(firstTail) {}

  std::uint64_t reserve_head() noexcept {
    return head.fetch_add(1, std::memory_order_relaxed);
  }

  std::uint64_t reserve_tail() noexcept {
    return tail.fetch_add(1, std::memory_order_relaxed);
  }

  std::uint64_t current_head() const noexcept {
    return head.load(std::memory_order_relaxed);
  }

  std::uint64_t current_tail() const noexcept {
    return tail.load(std::memory_order_relaxed);
  }

  void finalize() noexcept {
    tail.fetch_or(FinalizeBit, std::memory_order_seq_cst);
  }

  bool catchup_if_empty(std::uint64_t nextHead) noexcept {
    return catchup_if_empty(current_tail(), nextHead);
  }

  // Returns whether the observed tail had reached the end of the scan. A
  // concurrent reservation may already have advanced tail by the time we CAS.
  bool catchup_if_empty(std::uint64_t observedTail,
                        std::uint64_t nextHead) noexcept {
    if ((observedTail & TailMask) > nextHead) {
      return false;
    }
    while (!tail.compare_exchange_weak(observedTail,
                                       nextHead | (observedTail & FinalizeBit),
                                       std::memory_order_relaxed)) {
      nextHead = current_head();
      observedTail = current_tail();
      if ((observedTail & TailMask) >= nextHead) {
        break;
      }
    }
    return true;
  }

private:
  alignas(CacheLineBytes) std::atomic<std::uint64_t> head;
  alignas(CacheLineBytes) std::atomic<std::uint64_t> tail;
};

template <std::size_t Size, bool CanFinalize = false> class SCQ_IndexQueue {
  static_assert(Size > 0, "SCQ size must be greater than zero");
  static_assert((Size & (Size - 1)) == 0, "SCQ size must be a power of two");

  static constexpr std::size_t Threshold = 3 * Size - 1;
  static constexpr std::size_t Capacity = 2 * Size;
  static constexpr std::uint32_t NilIndex = static_cast<std::uint32_t>(-1);
  static constexpr std::uint32_t CycleMask = 0x7FFF'FFFF;
  static constexpr std::uint32_t CycleSignBit = 0x4000'0000;

public:
  // The initial cycle contains any preloaded entries; enqueues start in the
  // next cycle. The default initializes exactly one cycle of ticket history.
  constexpr explicit SCQ_IndexQueue(bool empty = true,
                                    std::uint32_t initialCycle = 0) noexcept
      : tickets(first_tail(initialCycle) - (empty ? 0 : Size),
                first_tail(initialCycle)),
        threshold(empty ? -1 : static_cast<int>(Threshold)) {
    for (std::size_t i = 0; i < Capacity; ++i) {
      buffer[i].store(pack(true, initialCycle & CycleMask, NilIndex),
                      std::memory_order_relaxed);
    }

    if (!empty) {
      for (std::size_t i = 0; i < Size; ++i) {
        buffer[Layout::remap(i + Size)].store(
            pack(true, initialCycle & CycleMask, static_cast<std::uint32_t>(i)),
            std::memory_order_relaxed);
      }
    }
  }

  auto enqueue(std::uint32_t index) noexcept
      -> std::conditional_t<CanFinalize, bool, void> {
    if constexpr (CanFinalize) {
      for (;;) {
        const auto tailValue = tickets.reserve_tail();
        if ((tailValue & SCQ_Tickets::FinalizeBit) != 0) {
          return false;
        }
        if (enqueue_slot(tailValue & SCQ_Tickets::TailMask, index)) {
          return true;
        }
      }
    } else {
      while (!try_enqueue(index)) {
      }
    }
  }

  bool dequeue(std::uint32_t &index) noexcept {
    if (threshold.load(std::memory_order_relaxed) <= 0) {
      return false; // Threshold reached
    }

    for (;;) {
      const auto headIndex = tickets.reserve_head();
      const auto bufferIndex = Layout::remap(headIndex);
      std::uint32_t cycle = cycle_for(headIndex);

      for (;;) {
        std::uint64_t entry =
            buffer[bufferIndex].load(std::memory_order_relaxed);
        Cell cell = unpack(entry);

        if (cell.cycle == cycle) {
          std::uint64_t consumedEntry = buffer[bufferIndex].fetch_or(
              pack(false, 0, NilIndex), std::memory_order_relaxed);
          index = unpack(consumedEntry).index;
          if (index == NilIndex) {
            tickets.catchup_if_empty(headIndex + 1);
            threshold.fetch_sub(1, std::memory_order_relaxed);
            return false; // Queue is empty
          }
          return true;
        }

        Cell newCell = {cell.index, cell.cycle, false};
        if (cell.index == NilIndex) {
          newCell = {NilIndex, cycle, cell.safe};
        }

        if (cycle_before(cell.cycle, cycle)) {
          if (!buffer[bufferIndex].compare_exchange_strong(
                  entry, pack(newCell), std::memory_order_relaxed)) {
            continue;
          }
        }

        if (tickets.catchup_if_empty(headIndex + 1)) {
          threshold.fetch_sub(1, std::memory_order_relaxed);
          return false; // Queue is empty
        }

        if (threshold.fetch_sub(1, std::memory_order_relaxed) <= 0) {
          return false; // Threshold reached
        }
        break;
      }
    }
  }

  void finalize() noexcept
    requires(CanFinalize)
  {
    tickets.finalize();
  }

  void reset_threshold() noexcept {
    threshold.store(Threshold, std::memory_order_seq_cst);
  }

private:
  // Give focused index-queue tests access without exposing a one-ticket
  // operation as part of the queue's working API.
  template <std::size_t> friend struct SCQIndexQueueTestAccess;

  bool try_enqueue(std::uint32_t index) noexcept
    requires(!CanFinalize)
  {
    return enqueue_slot(tickets.reserve_tail() & SCQ_Tickets::TailMask, index);
  }

  struct Cell {
    std::uint32_t index;
    std::uint32_t cycle;
    bool safe;
  };

  bool enqueue_slot(std::uint64_t tailIndex, std::uint32_t index) noexcept {
    const auto bufferIndex = Layout::remap(tailIndex);
    std::uint32_t cycle = cycle_for(tailIndex);

    for (;;) {
      std::uint64_t entry = buffer[bufferIndex].load(std::memory_order_relaxed);
      Cell cell = unpack(entry);

      if (!cycle_before(cell.cycle, cycle) || cell.index != NilIndex ||
          (!cell.safe && tickets.current_head() > tailIndex)) {
        return false; // Slot is in use or dequeuer has already passed it -
                      // Failure
      }

      if (buffer[bufferIndex].compare_exchange_strong(
              entry, pack(true, cycle, index), std::memory_order_relaxed)) {
        if (threshold.load(std::memory_order_relaxed) != Threshold) {
          threshold.store(Threshold, std::memory_order_relaxed);
        }
        return true; // Success
      }
    }
  }

  static constexpr std::uint64_t
  first_tail(std::uint32_t initialCycle) noexcept {
    return (static_cast<std::uint64_t>(initialCycle & CycleMask) + 1) *
           Capacity;
  }

  static std::uint32_t cycle_for(std::uint64_t ticket) noexcept {
    return static_cast<std::uint32_t>(ticket >> std::countr_zero(Capacity)) &
           CycleMask;
  }

  static bool cycle_before(std::uint32_t first, std::uint32_t second) noexcept {
    // Interpret the modular difference as a signed 31-bit value.
    return ((first - second) & CycleSignBit) != 0;
  }

  std::uint64_t pack(const Cell &cell) const noexcept {
    return pack(cell.safe, cell.cycle, cell.index);
  }

  std::uint64_t pack(bool safe, std::uint32_t cycle,
                     std::uint32_t index) const noexcept {
    return (static_cast<std::uint64_t>(safe) << 63) |
           (static_cast<std::uint64_t>(cycle) << 32) | index;
  }

  Cell unpack(std::uint64_t value) const noexcept {
    Cell cell;
    cell.index = static_cast<std::uint32_t>(value & 0xFFFFFFFF);
    cell.cycle = static_cast<std::uint32_t>(value >> 32) & CycleMask;
    cell.safe = static_cast<bool>(value >> 63);
    return cell;
  }

  using BufferCell = std::atomic<std::uint64_t>;
  using Layout = CacheRemap<BufferCell, Capacity>;

  SCQ_Tickets tickets;
  std::atomic<int> threshold;
  alignas(Layout::line_bytes) std::array<BufferCell, Capacity> buffer;
};

} // namespace _detail

template <typename T, std::size_t Capacity, bool CanFinalize = false>
class SCQ {
  static_assert(Capacity > 0, "SCQ capacity must be greater than zero");
  static_assert((Capacity & (Capacity - 1)) == 0,
                "SCQ capacity must be a power of two");

  static constexpr bool ExtractNoexcept =
      std::is_move_assignable_v<T> ? std::is_nothrow_move_assignable_v<T>
                                   : std::is_nothrow_copy_assignable_v<T>;

public:
  SCQ() noexcept(std::is_nothrow_default_constructible_v<T>)
      : allocQueue(true), freeQueue(false) {}

  // Full queues reject without touching the input. Finalizable segments may
  // reject publication after assignment has already consumed the input.
  // If a payload operation throws, no element is published and the slot is
  // recycled. Progress depends in part on the user-defined payload operation.
  bool try_enqueue(const T &item) noexcept(std::is_nothrow_copy_assignable_v<T>)
    requires(std::is_copy_assignable_v<T>)
  {
    return try_store(
        [&](T &slot) noexcept(std::is_nothrow_copy_assignable_v<T>) {
          slot = item;
        });
  }

  bool try_enqueue(T &&item) noexcept(std::is_nothrow_move_assignable_v<T>)
    requires(std::is_move_assignable_v<T>)
  {
    return try_store(
        [&](T &slot) noexcept(std::is_nothrow_move_assignable_v<T>) {
          slot = std::move(item);
        });
  }

  template <typename... Args>
  bool try_emplace(Args &&...args) noexcept(
      std::is_nothrow_constructible_v<T, Args...> &&
      std::is_nothrow_move_assignable_v<T>)
    requires(std::is_constructible_v<T, Args...> &&
             std::is_move_assignable_v<T>)
  {
    return try_store(
        [&](T &slot) noexcept(std::is_nothrow_constructible_v<T, Args...>
                                  &&std::is_nothrow_move_assignable_v<T>) {
          slot = T(std::forward<Args>(args)...);
        });
  }

  void finalize() noexcept
    requires(CanFinalize)
  {
    allocQueue.finalize();
  }

  void reset_threshold() noexcept { allocQueue.reset_threshold(); }

  // False leaves item unchanged. If assignment throws, the element is
  // consumed, the slot is recycled, and item may have been modified.
  bool try_dequeue(T &item) noexcept(ExtractNoexcept)
    requires(std::is_move_assignable_v<T> || std::is_copy_assignable_v<T>)
  {
    std::uint32_t idx;
    if (!allocQueue.dequeue(idx)) {
      return false; // Empty
    }
    const auto sg =
        weft::make_scope_guard([&]() noexcept { freeQueue.enqueue(idx); });
    if constexpr (std::is_move_assignable_v<T>) {
      item = std::move(buffer[idx]);
    } else {
      item = std::as_const(buffer[idx]);
    }
    return true;
  }

private:
  template <typename, std::size_t> friend class LSCQ;

  using AllocationQueue = _detail::SCQ_IndexQueue<Capacity, CanFinalize>;
  using FreeQueue = _detail::SCQ_IndexQueue<Capacity>;

  template <typename Store, typename Reject>
  bool try_store(Store store, Reject reject) noexcept(
      std::is_nothrow_invocable_v<Store &, T &> &&
      std::is_nothrow_invocable_v<Reject &, T &>) {
    std::uint32_t idx;
    if (!freeQueue.dequeue(idx)) {
      if constexpr (CanFinalize) {
        allocQueue.finalize();
      }
      return false;
    }

    auto sg =
        weft::make_scope_guard([&]() noexcept { freeQueue.enqueue(idx); });
    store(buffer[idx]);

    if constexpr (CanFinalize) {
      if (!allocQueue.enqueue(idx)) {
        reject(buffer[idx]);
        return false;
      }
    } else {
      allocQueue.enqueue(idx);
    }
    sg.dismiss();
    return true;
  }

  template <typename Store>
  bool
  try_store(Store store) noexcept(std::is_nothrow_invocable_v<Store &, T &>) {
    return try_store(store, [](T &) noexcept {});
  }

  AllocationQueue allocQueue;
  FreeQueue freeQueue;
  std::array<T, Capacity> buffer;
};

} // namespace weft

#endif // WEFT_SCQ_HXX
