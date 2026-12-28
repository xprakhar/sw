#ifndef WEFT_UMPMC_QUEUE_HXX
#define WEFT_UMPMC_QUEUE_HXX

#include "mpmc_queue.hxx"
#include <cstddef>
#include <memory>

namespace weft {
template <typename T, std::size_t RingSize = 64>
  requires(std::is_default_constructible_v<T> &&
           ((std::is_copy_constructible_v<T> && std::is_copy_assignable_v<T>) ||
            (std::is_move_constructible_v<T> && std::is_move_assignable_v<T>)))
class umpmc_queue {
  static_assert(RingSize > 0, "umpmc_queue size must be greater than zero");
  static_assert((RingSize & (RingSize - 1)) == 0,
                "umpmc_queue size must be a power of two");

  struct node {
    mpmc_queue<T, RingSize, true> queue;
    Atom<node *> next;

    node() : next(nullptr) {}
  };

public:
  umpmc_queue() : head_(nullptr), tail_(nullptr) {
    node *n = new node;
    head_.store(n, std::memory_order_relaxed);
    tail_.store(n, std::memory_order_relaxed);
  }

  ~umpmc_queue() = default; /* memory reclaimation deferred */

  void push(const T &item)
    requires(std::is_copy_assignable_v<T>)
  {
    push_impl(item);
  }

  void push(T &&item)
    requires(std::is_move_assignable_v<T>)

  {
    push_impl(std::move(item));
  }

  template <typename... Args>
  void emplace(Args &&...args)
    requires(std::is_constructible_v<T, Args...> &&
             (std::is_move_assignable_v<T> || std::is_copy_assignable_v<T>))
  {
    T item(std::forward<Args>(args)...);
    push(std::move(item));
  }

  bool pop(T &item) noexcept(std::is_move_assignable_v<T>
                                 ? std::is_nothrow_move_assignable_v<T>
                                 : std::is_nothrow_copy_assignable_v<T>)
    requires(std::is_move_assignable_v<T> || std::is_copy_assignable_v<T>)
  {
    for (;;) {
      node *n = head_.load(std::memory_order_acquire);
      if (n->queue.pop(item)) {
        return true;
      }

      node *next = n->next.load(std::memory_order_acquire);
      if (next == nullptr) {
        return false;
      }

      n->queue.reset_threshold();
      if (n->queue.pop(item)) {
        return true;
      }

      node *expected = n;
      head_.compare_exchange_strong(expected, next, std::memory_order_release,
                                    std::memory_order_relaxed);
    }
  }

private:
  template <typename U> void
  push_impl(U &&item) /* this function allocates; thus can't be noexcept */ {
    for (;;) {
      node *n = tail_.load(std::memory_order_acquire);
      node *next = n->next.load(std::memory_order_acquire);
      if (next != nullptr) {
        tail_.compare_exchange_weak(n, next, std::memory_order_release,
                                    std::memory_order_relaxed);
        continue;
      }

      // If finalization wins after a move, recover the input before retrying.
      // A throwing recovery propagates; the segment still recycles its slot.
      if (n->queue.push(std::forward<U>(item))) {
        return;
      }

      std::unique_ptr<node> newNode(new node);
      // Link an empty segment so losing the link race cannot consume item.

      node *expected = nullptr;
      if (n->next.compare_exchange_strong(expected, newNode.get(),
                                          std::memory_order_release,
                                          std::memory_order_relaxed)) {
        tail_.compare_exchange_strong(n, newNode.get(),
                                      std::memory_order_release,
                                      std::memory_order_relaxed);
        newNode.release();
      }
    }
  }

  Atom<node *> head_;
  Atom<node *> tail_;
};

} // namespace weft

#endif // WEFT_UMPMC_QUEUE_HXX
