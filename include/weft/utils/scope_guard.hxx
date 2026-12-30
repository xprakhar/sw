#ifndef WEFT_SCOPE_GUARD_HXX
#define WEFT_SCOPE_GUARD_HXX

#include <concepts>
#include <type_traits>
#include <utility>

namespace weft {
namespace detail {

template <typename Callback>
concept ScopeGuardCallback = requires(Callback &callback) {
  { callback() } noexcept -> std::same_as<void>;
} && std::is_nothrow_destructible_v<Callback>;

template <ScopeGuardCallback Callback> class scope_guard;

template <ScopeGuardCallback Callback>
[[nodiscard]] scope_guard<Callback>
make_scope_guard(Callback &&callback) noexcept(
    std::is_nothrow_constructible_v<Callback, Callback &&>);

template <ScopeGuardCallback Callback> class [[nodiscard]] scope_guard final {
public:
  using callback_type = Callback;

  scope_guard(scope_guard &&other) noexcept(
      std::is_nothrow_constructible_v<Callback, Callback &&>)
      : m_callback(std::forward<Callback>(other.m_callback)),
        m_active(std::exchange(other.m_active, false)) {}

  ~scope_guard() noexcept {
    if (m_active) {
      m_callback();
    }
  }

  void dismiss() noexcept { m_active = false; }

  scope_guard() = delete;
  scope_guard(const scope_guard &) = delete;
  scope_guard &operator=(const scope_guard &) = delete;
  scope_guard &operator=(scope_guard &&) = delete;

private:
  explicit scope_guard(Callback &&callback) noexcept(
      std::is_nothrow_constructible_v<Callback, Callback &&>)
      : m_callback(std::forward<Callback>(callback)), m_active(true) {}

  friend scope_guard<Callback> make_scope_guard<Callback>(Callback &&) noexcept(
      std::is_nothrow_constructible_v<Callback, Callback &&>);

  Callback m_callback;
  bool m_active;
};

template <ScopeGuardCallback Callback>
[[nodiscard]] scope_guard<Callback>
make_scope_guard(Callback &&callback) noexcept(
    std::is_nothrow_constructible_v<Callback, Callback &&>) {
  return scope_guard<Callback>{std::forward<Callback>(callback)};
}

} // namespace detail

using detail::make_scope_guard;

} // namespace weft

#endif // WEFT_SCOPE_GUARD_HXX
