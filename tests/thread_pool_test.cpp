#include "base/thread_pool.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

namespace cyber {
namespace base {
namespace {

TEST(ThreadPoolTest, ReturnsFutureResults) {
  ThreadPool pool(2);

  auto first = pool.Enqueue([](int value) { return value * value; }, 5);
  auto second = pool.Enqueue([](int lhs, int rhs) { return lhs + rhs; }, 7, 8);

  EXPECT_EQ(first.get(), 25);
  EXPECT_EQ(second.get(), 15);
}

TEST(ThreadPoolTest, PropagatesTaskExceptionsThroughFuture) {
  ThreadPool pool(1);

  auto future = pool.Enqueue([] {
    throw std::runtime_error("task failed");
    return 0;
  });

  EXPECT_THROW(
      {
        try {
          future.get();
        } catch (const std::runtime_error& error) {
          EXPECT_STREQ(error.what(), "task failed");
          throw;
        }
      },
      std::runtime_error);
}

TEST(ThreadPoolTest, SupportsMoveOnlyArguments) {
  ThreadPool pool(1);

  auto future = pool.Enqueue(
      [](std::unique_ptr<int> value) { return *value; },
      std::make_unique<int>(42));

  EXPECT_EQ(future.get(), 42);
}

TEST(ThreadPoolTest, WorkersExecuteTasksConcurrently) {
  constexpr int kTaskCount = 8;
  ThreadPool pool(4);
  std::atomic<int> active{0};
  std::atomic<int> max_active{0};
  std::atomic<int> completed{0};

  for (int i = 0; i < kTaskCount; ++i) {
    pool.Enqueue([&] {
      const int current = active.fetch_add(1) + 1;
      int observed = max_active.load();
      while (observed < current &&
             !max_active.compare_exchange_weak(observed, current)) {
      }

      std::this_thread::sleep_for(std::chrono::milliseconds(15));
      active.fetch_sub(1);
      completed.fetch_add(1);
    });
  }

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (completed.load() < kTaskCount &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  EXPECT_EQ(completed.load(), kTaskCount);
  EXPECT_GE(max_active.load(), 2);
}

TEST(ThreadPoolTest, ReturnsInvalidFutureWhenQueueIsFull) {
  ThreadPool pool(1, 1);
  std::atomic<bool> started{false};
  std::atomic<bool> release{false};

  auto running = pool.Enqueue([&] {
    started.store(true, std::memory_order_release);
    while (!release.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
  });

  while (!started.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }

  auto queued = pool.Enqueue([] { return 1; });
  ASSERT_TRUE(queued.valid());

  auto rejected = pool.Enqueue([] { return 2; });
  EXPECT_FALSE(rejected.valid());

  release.store(true, std::memory_order_release);
  running.get();
  EXPECT_EQ(queued.get(), 1);
}

TEST(ThreadPoolTest, PreservesLooseZeroCapacityConstruction) {
  EXPECT_NO_THROW({
    ThreadPool no_workers(0, 1);
    ThreadPool no_capacity(1, 0);
  });

  ThreadPool no_capacity(1, 0);
  auto rejected = no_capacity.Enqueue([] { return 1; });
  EXPECT_FALSE(rejected.valid());
}

TEST(ThreadPoolTest, DestructorStopsWithoutDrainingPendingTasks) {
  std::atomic<bool> running_started{false};
  std::atomic<bool> release_running{false};
  std::atomic<bool> pending_executed{false};

  std::thread releaser;
  {
    ThreadPool pool(1, 2);
    pool.Enqueue([&] {
      running_started.store(true, std::memory_order_release);
      while (!release_running.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
    });

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!running_started.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::yield();
    }

    const bool started = running_started.load(std::memory_order_acquire);
    if (!started) {
      release_running.store(true, std::memory_order_release);
    }
    ASSERT_TRUE(started);

    releaser = std::thread([&] {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      release_running.store(true, std::memory_order_release);
    });

    pool.Enqueue([&] {
      pending_executed.store(true, std::memory_order_release);
    });
  }

  releaser.join();
  EXPECT_FALSE(pending_executed.load(std::memory_order_acquire));
}

}  // namespace
}  // namespace base
}  // namespace cyber
