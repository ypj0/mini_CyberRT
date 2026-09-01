#include "base/wait_strategy.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

namespace cyber {
namespace base {
namespace {

TEST(WaitStrategyTest, LegacyNotificationIsNotLostBeforeWait) {
  BlockWaitStrategy strategy;

  strategy.NotifyOne();
  EXPECT_TRUE(strategy.EmptyWait());
}

TEST(WaitStrategyTest, NotificationReleasesBlockedWaiter) {
  BlockWaitStrategy strategy;
  std::atomic<bool> wait_result{false};

  std::thread waiter([&] {
    wait_result.store(
        strategy.EmptyWait(),
        std::memory_order_release);
  });

  strategy.NotifyOne();
  waiter.join();

  EXPECT_TRUE(wait_result.load(std::memory_order_acquire));
}

TEST(WaitStrategyTest, BreakAllWaitReleasesBlockedWaiter) {
  BlockWaitStrategy strategy;
  std::atomic<bool> wait_result{true};

  std::thread waiter([&] {
    wait_result.store(
        strategy.EmptyWait(),
        std::memory_order_release);
  });

  strategy.BreakAllWait();
  waiter.join();

  EXPECT_FALSE(wait_result.load(std::memory_order_acquire));
}

TEST(WaitStrategyTest, TimeoutReturnsFalseWhenNoEventArrives) {
  TimeoutBlockWaitStrategy strategy(5);

  const auto begin = std::chrono::steady_clock::now();
  EXPECT_FALSE(strategy.EmptyWait());
  const auto elapsed = std::chrono::steady_clock::now() - begin;

  EXPECT_GE(elapsed, std::chrono::milliseconds(1));
}

TEST(WaitStrategyTest, SleepWaitStrategyCanChangeAndBreak) {
  SleepWaitStrategy strategy(1);

  EXPECT_TRUE(strategy.EmptyWait());
  strategy.SetSleepTimeMicroSeconds(1);
  EXPECT_TRUE(strategy.EmptyWait());
  strategy.BreakAllWait();
  EXPECT_FALSE(strategy.EmptyWait());
}

TEST(WaitStrategyTest, YieldWaitStrategyCanBreak) {
  YieldWaitStrategy strategy;

  EXPECT_TRUE(strategy.EmptyWait());
  strategy.BreakAllWait();
  EXPECT_FALSE(strategy.EmptyWait());
}

TEST(WaitStrategyTest, BusySpinWaitStrategyCanBreak) {
  BusySpinWaitStrategy strategy;

  EXPECT_TRUE(strategy.EmptyWait());
  strategy.BreakAllWait();
  EXPECT_FALSE(strategy.EmptyWait());
}

TEST(WaitStrategyTest, BasePointerUsesVirtualDestructor) {
  std::unique_ptr<WaitStrategy> strategy(new BlockWaitStrategy());
  strategy.reset();
  SUCCEED();
}

}  // namespace
}  // namespace base
}  // namespace cyber
