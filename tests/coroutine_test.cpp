#include "coroutine/task.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

#include "gtest/gtest.h"

#include "coroutine/sleep.h"
#include "coroutine/sync_wait.h"
#include "coroutine/task_runner.h"
#include "coroutine/thread_pool_executor.h"

namespace cyber {
namespace coroutine {
namespace {

Task<int> LeafTask(const int value) {
  co_return value;
}

Task<int> ParentTask() {
  const int value = co_await LeafTask(41);
  co_return value + 1;
}

Task<std::unique_ptr<int>> MoveOnlyTask() {
  co_return std::make_unique<int>(9);
}

Task<int> ThrowingTask() {
  throw std::runtime_error("coroutine failure");
  co_return 0;
}

Task<int> CatchingParentTask() {
  try {
    co_await ThrowingTask();
  } catch (const std::runtime_error&) {
    co_return 7;
  }
  co_return 0;
}

Task<void> SleepTask(std::atomic<bool>& resumed) {
  co_await SleepFor(std::chrono::milliseconds(10));
  resumed.store(true, std::memory_order_release);
}

Task<void> ThreadPoolTask(std::atomic<bool>& ran) {
  ran.store(true, std::memory_order_release);
  co_return;
}

TEST(CoroutineTaskTest, IsLazyAndSupportsNestedAwait) {
  auto task = ParentTask();
  EXPECT_FALSE(task.Done());

  EXPECT_EQ(SyncWait(std::move(task)), 42);
}

TEST(CoroutineTaskTest, SupportsMoveOnlyResults) {
  auto task = MoveOnlyTask();
  std::unique_ptr<int> result = SyncWait(std::move(task));

  ASSERT_NE(result, nullptr);
  EXPECT_EQ(*result, 9);
}

TEST(CoroutineTaskTest, PropagatesExceptions) {
  auto task = ThrowingTask();

  EXPECT_THROW(SyncWait(std::move(task)), std::runtime_error);
}

TEST(CoroutineTaskTest, PropagatesNestedExceptionThroughSymmetricTransfer) {
  auto task = CatchingParentTask();

  EXPECT_EQ(SyncWait(std::move(task)), 7);
}

TEST(CoroutineTaskTest, SleepResumesThroughExecutor) {
  ManualExecutor executor;
  std::atomic<bool> resumed{false};

  auto runner = RunTask(SleepTask(resumed), executor);
  executor.RunAll();
  EXPECT_FALSE(runner->Done());

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (!runner->Done() && std::chrono::steady_clock::now() < deadline) {
    executor.RunAll();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }

  EXPECT_TRUE(runner->Done());
  EXPECT_TRUE(resumed.load(std::memory_order_acquire));
}

TEST(CoroutineTaskTest, RunsOnExistingThreadPool) {
  base::ThreadPool pool(1, 32);
  ThreadPoolExecutor executor(pool);
  std::atomic<bool> ran{false};

  auto runner = RunTask(ThreadPoolTask(ran), executor);

  ASSERT_TRUE(runner->WaitFor(std::chrono::seconds(1)));
  EXPECT_TRUE(runner->Done());
  EXPECT_TRUE(ran.load(std::memory_order_acquire));
  EXPECT_EQ(runner->Exception(), nullptr);
}

TEST(CoroutineTaskTest, ExposesRootTaskExceptionThroughRunner) {
  ManualExecutor executor;
  auto runner = RunTask(ThrowingTask(), executor);

  executor.RunAll();

  EXPECT_TRUE(runner->Done());
  EXPECT_NE(runner->Exception(), nullptr);
}

}  // namespace
}  // namespace coroutine
}  // namespace cyber
