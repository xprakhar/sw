#include <weft/utils/scope_guard.hxx>
#include <weft/queue/mpmc_queue.hxx>

#include <gtest/gtest.h>

#include <memory>
#include <stdexcept>
#include <utility>

namespace {

template <typename Callback>
concept CanMakeScopeGuard = requires(Callback &&callback) {
  weft::make_scope_guard(std::forward<Callback>(callback));
};

struct LvalueOnly {
  void operator()() & noexcept {}
};

struct RvalueOnly {
  void operator()() && noexcept {}
};

// This translation unit includes scope_guard before SCQ. Acceptance must
// depend on the actual lvalue invocation, not on header inclusion order.
static_assert(CanMakeScopeGuard<LvalueOnly>);
static_assert(!CanMakeScopeGuard<RvalueOnly>);
static_assert(!CanMakeScopeGuard<decltype([] {})>);
static_assert(CanMakeScopeGuard<decltype([]() noexcept {})>);
static_assert(!CanMakeScopeGuard<decltype([]() noexcept { return 1; })>);
static_assert(!CanMakeScopeGuard<int>);

TEST(ScopeGuardTest, ExecutesOnScopeExit) {
  int calls = 0;
  {
    const auto guard = weft::make_scope_guard([&]() noexcept { ++calls; });
    EXPECT_EQ(calls, 0);
  }
  EXPECT_EQ(calls, 1);
}

TEST(ScopeGuardTest, DismissSuppressesCallback) {
  int calls = 0;
  {
    auto guard = weft::make_scope_guard([&]() noexcept { ++calls; });
    guard.dismiss();
    guard.dismiss();
  }
  EXPECT_EQ(calls, 0);
}

TEST(ScopeGuardTest, MoveTransfersCleanupExactlyOnce) {
  int calls = 0;
  {
    auto guard = weft::make_scope_guard(
        [&, value = std::make_unique<int>(7)]() noexcept { calls += *value; });
    auto moved = std::move(guard);
    EXPECT_EQ(calls, 0);
  }
  EXPECT_EQ(calls, 7);
}

TEST(ScopeGuardTest, MovingDismissedGuardDoesNotReactivateIt) {
  int calls = 0;
  {
    auto guard = weft::make_scope_guard([&]() noexcept { ++calls; });
    guard.dismiss();
    auto moved = std::move(guard);
  }
  EXPECT_EQ(calls, 0);
}

TEST(ScopeGuardTest, ExecutesDuringExceptionUnwinding) {
  int calls = 0;
  EXPECT_THROW(
      {
        auto guard = weft::make_scope_guard([&]() noexcept { ++calls; });
        throw std::runtime_error("test");
      },
      std::runtime_error);
  EXPECT_EQ(calls, 1);
}

TEST(ScopeGuardTest, AcceptsLvalueOnlyCallback) {
  LvalueOnly callback;
  const auto guard = weft::make_scope_guard(callback);
}

} // namespace
