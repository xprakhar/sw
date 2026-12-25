#include <cache_remap.hxx>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace sw {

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
    while (!tail.compare_exchange_weak(
        observedTail, nextHead | (observedTail & FinalizeBit),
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
  std::atomic<std::uint64_t> head;
  std::atomic<std::uint64_t> tail;
};

template <std::size_t Size> struct SCQ_IndexQueue {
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

  void enqueue(std::uint32_t index) noexcept {
    while (try_enqueue(index) != 0) {
    }
  }

  int try_enqueue(std::uint32_t index) noexcept {
    const auto tailValue = tickets.reserve_tail();
    if ((tailValue & SCQ_Tickets::FinalizeBit) != 0) {
      return -1;
    }
    if (!enqueue_slot(tailValue & SCQ_Tickets::TailMask, index)) {
      return 0;
    }
    return -1;
  }

  int try_dequeue(std::uint32_t &index) noexcept {
    if (threshold.load(std::memory_order_relaxed) <= 0) {
      return -1;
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
            return -1;
          }
          return 0;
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
          return -1;
        }

        if (threshold.fetch_sub(1, std::memory_order_relaxed) <= 0) {
          return -1;
        }
        break;
      }
    }
  }

  void finalize() noexcept { tickets.finalize(); }

  void reset_threshold() noexcept {
    threshold.store(Threshold, std::memory_order_seq_cst);
  }

private:
  struct Cell {
    std::uint32_t index;
    std::uint32_t cycle;
    bool safe;
  };

  int enqueue_slot(std::uint64_t tailIndex, std::uint32_t index) noexcept {
    const auto bufferIndex = Layout::remap(tailIndex);
    std::uint32_t cycle = cycle_for(tailIndex);

    for (;;) {
      std::uint64_t entry = buffer[bufferIndex].load(std::memory_order_relaxed);
      Cell cell = unpack(entry);

      if (!cycle_before(cell.cycle, cycle) || cell.index != NilIndex ||
          (!cell.safe && tickets.current_head() > tailIndex)) {
        return -1;
      }

      if (buffer[bufferIndex].compare_exchange_strong(
              entry, pack(true, cycle, index), std::memory_order_relaxed)) {
        if (threshold.load(std::memory_order_relaxed) != Threshold) {
          threshold.store(Threshold, std::memory_order_relaxed);
        }
        return 0;
      }
    }
  }

  static constexpr std::uint64_t first_tail(std::uint32_t initialCycle) noexcept {
    return (static_cast<std::uint64_t>(initialCycle & CycleMask) + 1) * Capacity;
  }

  static std::uint32_t cycle_for(std::uint64_t ticket) noexcept {
    return static_cast<std::uint32_t>(ticket / Capacity) & CycleMask;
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

template <typename T, std::size_t Capacity> class SCQ {
  static_assert(Capacity > 0, "SCQ capacity must be greater than zero");
  static_assert((Capacity & (Capacity - 1)) == 0,
                "SCQ capacity must be a power of two");

public:
  SCQ() : allocQueue(true), freeQueue(false) {}

  void enqueue(const T &item) {
    while (try_enqueue(item) != 0) {
    }
  }

  void enqueue(T &&item) {
    while (try_enqueue(std::move(item)) != 0) {
    }
  }

  int try_enqueue(const T &item) { return try_emplace(item); }

  int try_enqueue(T &&item) { return try_emplace(std::move(item)); }

  template <typename... Args>
  int try_emplace(Args &&...args)
    requires(std::is_nothrow_constructible_v<T, Args...>)
  {
    std::uint32_t idx;
    if (freeQueue.try_dequeue(idx) != 0) {
      allocQueue.finalize();
      return -1;
    }

    buffer[idx] = T(std::forward<Args>(args)...);

    if (allocQueue.try_enqueue(idx) != 0) {
      freeQueue.enqueue(idx);
      return -1;
    }
    return 0;
  }

  int try_dequeue(T &item) {
    std::uint32_t idx;
    if (allocQueue.try_dequeue(idx) != 0) {
      return -1;
    }
    item = std::move(buffer[idx]);
    freeQueue.enqueue(idx);
    return 0;
  }

  void finalize() noexcept { allocQueue.finalize(); }

  void reset_threshold() noexcept { allocQueue.reset_threshold(); }

private:
  _detail::SCQ_IndexQueue<Capacity> allocQueue;
  _detail::SCQ_IndexQueue<Capacity> freeQueue;
  std::array<T, Capacity> buffer;
};

template <typename T, std::size_t Capacity> class LSCQ {
  static_assert(Capacity > 0, "LSCQ capacity must be greater than zero");
  static_assert((Capacity & (Capacity - 1)) == 0,
                "LSCQ capacity must be a power of two");

private:
  struct Node {
    SCQ<T, Capacity> queue;
    std::atomic<Node *> next;

    Node() : next(nullptr) {}
  };

public:
  LSCQ() : head(nullptr), tail(nullptr) {
    Node *node = new Node;
    head.store(node, std::memory_order_relaxed);
    tail.store(node, std::memory_order_relaxed);
  }

  ~LSCQ() = default; /* Intentionally leak memory */

  LSCQ(const LSCQ &) = delete;
  LSCQ &operator=(const LSCQ &) = delete;

  void enqueue(const T &item) { enqueue_impl(item); }

  void enqueue(T &&item) { enqueue_impl(std::move(item)); }

  template <typename... Args> int emplace(Args &&...args) {
    T item(std::forward<Args>(args)...);
    return enqueue(std::move(item));
  }

  int try_dequeue(T &item) {
    for (;;) {
      Node *node = head.load(std::memory_order_acquire);
      T value;
      if (node->queue.try_dequeue(value) == 0) {
        item = std::move(value);
        return 0;
      }

      Node *next = node->next.load(std::memory_order_acquire);
      if (next == nullptr) {
        return -1;
      }

      node->queue.reset_threshold();
      if (node->queue.try_dequeue(value) == 0) {
        item = std::move(value);
        return 0;
      }

      Node *expected = node;
      head.compare_exchange_strong(expected, next, std::memory_order_release,
                                   std::memory_order_relaxed);
    }
  }

private:
  template <typename U> void enqueue_impl(U &&item) {
    for (;;) {
      Node *node = tail.load(std::memory_order_acquire);
      Node *next = node->next.load(std::memory_order_acquire);
      if (next != nullptr) {
        tail.compare_exchange_weak(node, next, std::memory_order_release,
                                   std::memory_order_relaxed);
        continue;
      }

      if (node->queue.try_enqueue(std::forward<U>(item)) == 0) {
        return;
      }

      std::unique_ptr<Node> newNode(new Node);
      newNode->queue.enqueue(std::forward<U>(item));

      Node *expected = nullptr;
      if (node->next.compare_exchange_strong(expected, newNode.get(),
                                             std::memory_order_release,
                                             std::memory_order_relaxed)) {
        tail.compare_exchange_strong(node, newNode.get(),
                                     std::memory_order_release,
                                     std::memory_order_relaxed);
        newNode.release();
        return;
      }
    }
  }

  std::atomic<Node *> head;
  std::atomic<Node *> tail;
};

} // namespace sw
