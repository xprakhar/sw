#ifndef WEFT_DETAIL_MPMC_QUEUE_HXX
#define WEFT_DETAIL_MPMC_QUEUE_HXX

#include "../../type_alias.hxx"
#include "../../utils/cache_remap.hxx"
#include "../../utils/scope_guard.hxx"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

namespace weft::detail {

#if defined(WEFT_MPMC_QUEUE_TEST_ACCESS)
class test_access;
#endif

template <typename T, std::uint64_t Size, bool Finalizable>
  requires(std::is_default_constructible_v<T> &&
           (std::is_copy_assignable_v<T> || std::is_move_assignable_v<T>))
class mpmc_queue {
  static_assert(Size > 0, "mpmc_queue size must be greater than zero");
  static_assert((Size & (Size - 1)) == 0,
                "mpmc_queue size must be a power of two");

public:
  constexpr mpmc_queue() : fq_{false}, aq_{} {}

  [[nodiscard]] bool
  push(const T &item) noexcept(std::is_nothrow_copy_assignable_v<T>)
    requires(std::is_copy_assignable_v<T>)
  {
    return push_impl(
        [&](T &slot) noexcept(std::is_nothrow_copy_assignable_v<T>) {
          slot = item;
        });
  }

  [[nodiscard]] bool
  push(T &&item) noexcept(std::is_nothrow_move_assignable_v<T>)
    requires(std::is_move_assignable_v<T>)
  {
    return push_impl(
        [&](T &slot) noexcept(std::is_nothrow_move_assignable_v<T>) {
          slot = std::move(item);
        },
        [&](T &slot) noexcept(std::is_nothrow_move_assignable_v<T>) {
          item = std::move(slot);
        });
  }

  template <typename... Args>
  [[nodiscard]] bool emplace(Args &&...args) noexcept(
      std::is_nothrow_constructible_v<T, Args...> &&
      std::is_nothrow_move_assignable_v<T>)
    requires(std::is_constructible_v<T, Args...> &&
             std::is_move_assignable_v<T>)
  {
    return push_impl(
        [&](T &slot) noexcept(std::is_nothrow_constructible_v<T, Args...>
                                  &&std::is_nothrow_move_assignable_v<T>) {
          slot = std::move(T(std::forward<Args>(args)...));
        });
  }

  [[nodiscard]] bool
  pop(T &out) noexcept(std::is_move_assignable_v<T>
                           ? std::is_nothrow_move_assignable_v<T>
                           : std::is_nothrow_copy_assignable_v<T>)
    requires(std::is_move_assignable_v<T> || std::is_copy_assignable_v<T>)
  {
    std::uint32_t idx;
    if (!aq_.pop(idx)) {
      return false; /* empty */
    }

    auto sg = make_scope_guard([&]() noexcept { fq_.push(idx); });

    if constexpr (std::is_move_assignable_v<T>) {
      out = std::move(buffer_[idx]);
    } else {
      out = std::as_const(buffer_[idx]);
    }
    return true;
  }

  void reset_threshold() noexcept
    requires(Finalizable)
  {
    aq_.reset_threshold();
  }

private:
#if defined(WEFT_MPMC_QUEUE_TEST_ACCESS)
  friend class test_access;
#endif

  template <typename Store, typename Recover>
  [[nodiscard]] bool push_impl(Store &&store, Recover &&recover) noexcept(
      std::is_nothrow_invocable_v<Store, T &> &&
      std::is_nothrow_invocable_v<Recover, T &>)
    requires(std::is_invocable_v<Store, T &> &&
             std::is_invocable_v<Recover, T &>)
  {
    std::uint32_t idx;
    if (!fq_.pop(idx)) {
      if constexpr (Finalizable) {
        aq_.finalize();
      }
      return false; /* full */
    }

    auto sg = make_scope_guard([&]() noexcept { fq_.push(idx); });
    store(buffer_[idx]);

    if (!aq_.push(idx)) {
      recover(buffer_[idx]);
      return false;
    }
    sg.dismiss();
    return true;
  }

  template <typename Store>
  [[nodiscard]] bool
  push_impl(Store &&store) noexcept(std::is_nothrow_invocable_v<Store, T &>)
    requires(std::is_invocable_v<Store, T &>)
  {
    return push_impl(std::forward<Store>(store), [](T &) {});
  }

  inline void finalize() noexcept
    requires(Finalizable)
  {
    aq_.finalize();
  }

  template <bool Fin> struct internal_queue {
    static constexpr std::int64_t DEQ_BUDGET = 3 * Size - 1;
    static constexpr std::uint64_t INTERNAL_SIZE = 2 * Size;
    static constexpr std::uint64_t FINALIZE_BIT =
        Fin ? std::uint64_t{1} << 63 : std::uint64_t{0};
    static constexpr std::uint64_t TAIL_MASK =
        Fin ? FINALIZE_BIT - 1 : std::numeric_limits<std::uint64_t>::max();
    static constexpr std::uint32_t NIL_VAL =
        std::numeric_limits<std::uint32_t>::max();
    static constexpr std::uint32_t SAFE_MASK = std::uint32_t{1} << 31;
    static constexpr std::uint32_t CYCLE_MASK = SAFE_MASK - 1;

    static bool cycle_before(std::uint32_t first,
                             std::uint32_t second) noexcept {
      constexpr std::uint32_t CYCLE_SIGN_MASK = std::uint32_t{1} << 30;
      return ((first - second) & CYCLE_SIGN_MASK) != 0;
    }

    static std::uint32_t cycle_for(std::uint64_t ticket) noexcept {
      constexpr std::size_t shift = std::countr_zero(INTERNAL_SIZE);
      return static_cast<std::uint32_t>(ticket >> shift) & CYCLE_MASK;
    }

    std::uint64_t index_for(std::uint64_t ticket) const noexcept {
      return Layout::remap(ticket);
    }

  public:
    constexpr explicit internal_queue(bool is_empty = true) noexcept
        : head_{INTERNAL_SIZE},
          tail_{is_empty ? INTERNAL_SIZE : INTERNAL_SIZE + Size},
          threshold_{is_empty ? -1 : DEQ_BUDGET} {
      const auto zero = slot{true, 0, NIL_VAL};
      for (std::uint32_t slot_idx = 0; slot_idx != INTERNAL_SIZE; ++slot_idx) {
        buffer_[Layout::remap(slot_idx)].store(uint64_t(zero),
                                               std::memory_order_relaxed);
      }

      if (!is_empty) {
        for (std::uint32_t slot_idx = 0; slot_idx != Size; ++slot_idx) {
          buffer_[Layout::remap(slot_idx)].store(
              uint64_t(slot{true, 1, slot_idx}), std::memory_order_relaxed);
        }
        return;
      }
    }

    bool push(std::uint32_t index) noexcept {
      for (;;) {
        const auto tail = tail_.fetch_add(1, std::memory_order_acquire);
        const auto ticket = tail & TAIL_MASK;
        if constexpr (Fin) {
          if ((tail & FINALIZE_BIT) != 0) {
            return false;
          }
        }

        const auto slot_idx = index_for(ticket);
        const auto cycle = cycle_for(ticket);

        for (;;) {
          const auto packed = buffer_[slot_idx].load(std::memory_order_acquire);
          const auto s = slot{packed};

          if (!cycle_before(s.cycle, cycle) || s.value != NIL_VAL ||
              (!s.is_safe && head_.load(std::memory_order_relaxed) > ticket))
            break;

          std::uint64_t expected = packed;
          if (buffer_[slot_idx].compare_exchange_strong(
                  expected, uint64_t(slot{true, cycle, index}),
                  std::memory_order_release, std::memory_order_relaxed)) {
            reset_threshold();
            return true;
          }
        }
      }
    }

    bool pop(std::uint32_t &out) noexcept {
      if (threshold_.load(std::memory_order_relaxed) < 0)
        return false;

      for (;;) {
        const auto ticket = head_.fetch_add(1, std::memory_order_relaxed);
        const auto slot_idx = index_for(ticket);
        const auto cycle = cycle_for(ticket);

        for (;;) {
          const auto packed = buffer_[slot_idx].load(std::memory_order_acquire);
          const auto s = slot{packed};

          if (s.cycle == cycle) {
            const auto consumed = buffer_[slot_idx].fetch_or(
                uint64_t(slot{false, 0, NIL_VAL}), std::memory_order_release);
            out = slot{consumed}.value;
            return true;
          }

          std::uint64_t expected = packed;
          auto ns = slot{false, s.cycle, s.value};
          if (s.value == NIL_VAL)
            ns = slot{s.is_safe, cycle, s.value};
          if (cycle_before(s.cycle, cycle)) {
            if (!buffer_[slot_idx].compare_exchange_strong(
                    expected, uint64_t(ns), std::memory_order_release,
                    std::memory_order_relaxed)) {
              continue;
            }
          }

          const auto tail = tail_.load(std::memory_order_relaxed);
          if ((tail & TAIL_MASK) <= ticket + 1) {
            catchup(tail, ticket + 1);
            threshold_.fetch_sub(1, std::memory_order_relaxed);
            return false;
          }

          if (threshold_.fetch_sub(1, std::memory_order_relaxed) <= 0)
            return false;

          break;
        }
      }
    }

    void finalize() noexcept
      requires(Fin)
    {
      tail_.fetch_or(FINALIZE_BIT, std::memory_order_relaxed);
    }

    void reset_threshold() noexcept {
      if (threshold_.load(std::memory_order_relaxed) != DEQ_BUDGET) {
        threshold_.store(DEQ_BUDGET, std::memory_order_relaxed);
      }
    }

  private:
#if defined(WEFT_MPMC_QUEUE_TEST_ACCESS)
    friend class test_access;
#endif

    void catchup(std::uint64_t expected, std::uint64_t next_head) {
      // Retry on a tail change, not on a spurious CAS failure.
      while (!tail_.compare_exchange_strong(
          expected, next_head | (expected & FINALIZE_BIT),
          std::memory_order_relaxed, std::memory_order_relaxed)) {
        next_head = head_.load(std::memory_order_relaxed);
        if ((expected & TAIL_MASK) >= next_head) {
          break;
        }
      }
    }

    struct slot {
      explicit slot(bool is_safe, std::uint32_t cycle,
                    std::uint32_t value) noexcept
          : value{value}, cycle{cycle}, is_safe{is_safe} {}

      explicit slot(std::uint64_t packed) noexcept
          : value{static_cast<std::uint32_t>(packed)},
            cycle{static_cast<std::uint32_t>(packed >> 32) & CYCLE_MASK},
            is_safe{static_cast<bool>(packed >> 63)} {}

      explicit operator std::uint64_t() const noexcept {
        return (static_cast<std::uint64_t>(is_safe) << 63) |
               (static_cast<std::uint64_t>(cycle) << 32) | value;
      }

      std::uint32_t value;
      std::uint32_t cycle;
      bool is_safe;
    };

    using Buffer = Array<Atom<std::uint64_t>, INTERNAL_SIZE>;
    using Layout = CacheRemap<Atom<std::uint64_t>, INTERNAL_SIZE>;

    alignas(Layout::line_bytes) Atom<std::uint64_t> head_;
    alignas(Layout::line_bytes) Atom<std::uint64_t> tail_;
    alignas(Layout::line_bytes) Atom<std::int64_t> threshold_;
    alignas(Layout::line_bytes) Buffer buffer_;
  };

  internal_queue<false> fq_;
  internal_queue<Finalizable> aq_;
  Array<T, Size> buffer_;
};
} // namespace weft::detail

#endif // WEFT_DETAIL_MPMC_QUEUE_HXX
