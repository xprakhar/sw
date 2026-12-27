#ifndef WEFT_LSCQ_HXX
#define WEFT_LSCQ_HXX

#include "scq.hxx"
#include <cstddef>
#include <memory>

namespace weft {
template <typename T, std::size_t Capacity> class LSCQ {
  static_assert(Capacity > 0, "LSCQ capacity must be greater than zero");
  static_assert((Capacity & (Capacity - 1)) == 0,
                "LSCQ capacity must be a power of two");

private:
  struct Node {
    SCQ<T, Capacity, true> queue;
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

  void enqueue(const T &item) /* might allocate; can't be noexcept */
    requires(std::is_copy_assignable_v<T>)
  {
    enqueue_impl(item);
  }

  void enqueue(T &&item) /* might allocate; can't be noexcept */
    requires(std::is_move_assignable_v<T>)

  {
    enqueue_impl(std::move(item));
  }

  template <typename... Args>
  void emplace(Args &&...args) /* might allocate; can't be noexcept */
    requires(std::is_constructible_v<T, Args...> &&
             (std::is_move_assignable_v<T> || std::is_copy_assignable_v<T>))
  {
    T item(std::forward<Args>(args)...);
    enqueue_impl(std::move(item));
  }

  bool try_dequeue(T &item) noexcept(SCQ<T, Capacity, true>::ExtractNoexcept)
    requires(std::is_move_assignable_v<T> || std::is_copy_assignable_v<T>)
  {
    for (;;) {
      Node *node = head.load(std::memory_order_acquire);
      if (node->queue.try_dequeue(item)) {
        return true;
      }

      Node *next = node->next.load(std::memory_order_acquire);
      if (next == nullptr) {
        return false;
      }

      node->queue.reset_threshold();
      if (node->queue.try_dequeue(item)) {
        return true;
      }

      Node *expected = node;
      head.compare_exchange_strong(expected, next, std::memory_order_release,
                                   std::memory_order_relaxed);
    }
  }

private:
  template <typename U>
  void
  enqueue_impl(U &&item) /* this function allocates; thus can't be noexcept */ {
    for (;;) {
      Node *node = tail.load(std::memory_order_acquire);
      Node *next = node->next.load(std::memory_order_acquire);
      if (next != nullptr) {
        tail.compare_exchange_weak(node, next, std::memory_order_release,
                                   std::memory_order_relaxed);
        continue;
      }

      // If finalization wins after a move, recover the input before retrying.
      // A throwing recovery propagates; the segment still recycles its slot.
      if (node->queue.try_store(
              [&](T &slot) { slot = std::forward<U>(item); },
              [&](T &slot) {
                if constexpr (!std::is_lvalue_reference_v<U>) {
                  item = std::move(slot);
                }
              })) {
        return;
      }

      std::unique_ptr<Node> newNode(new Node);
      // Link an empty segment so losing the link race cannot consume item.

      Node *expected = nullptr;
      if (node->next.compare_exchange_strong(expected, newNode.get(),
                                             std::memory_order_release,
                                             std::memory_order_relaxed)) {
        tail.compare_exchange_strong(node, newNode.get(),
                                     std::memory_order_release,
                                     std::memory_order_relaxed);
        newNode.release();
      }
    }
  }

  std::atomic<Node *> head;
  std::atomic<Node *> tail;
};

} // namespace weft

#endif // WEFT_LSCQ_HXX
