#include "coroutine/task_context.h"

#include <atomic>
#include <chrono>
#include <memory>

#include "gtest/gtest.h"

#include "coroutine/executor.h"
#include "coroutine/sleep.h"
#include "coroutine/task.h"
#include "coroutine/task_runner.h"

namespace cyber {
namespace coroutine {
namespace {

Task<void> LongSleep(
    std::shared_ptr<TaskContext> context, std::atomic<bool>& resumed) {
  co_await SleepFor(std::chrono::hours(1), context.get());
  resumed.store(true, std::memory_order_release);
}

TEST(TaskContextTest, RequestsCancellationExactlyOnce) {
  auto context = std::make_shared<TaskContext>();
  int calls = 0;
  auto registration =
      std::make_shared<CancellationRegistration>([&] { ++calls; });

  context->Register(registration);
  EXPECT_FALSE(context->StopRequested());
  EXPECT_TRUE(context->RequestStop());
  EXPECT_TRUE(context->StopRequested());
  EXPECT_EQ(calls, 1);

  EXPECT_FALSE(context->RequestStop());
  context->Register(registration);
  EXPECT_EQ(calls, 1);
}

TEST(TaskContextTest, ExpiredRegistrationDoesNotKeepCallbackAlive) {
  auto context = std::make_shared<TaskContext>();
  int calls = 0;
  {
    auto registration =
        std::make_shared<CancellationRegistration>([&] { ++calls; });
    context->Register(registration);
  }

  context->RequestStop();

  EXPECT_EQ(calls, 0);
}

TEST(TaskContextTest, StopWakesSleepBeforeDeadline) {
  auto context = std::make_shared<TaskContext>();
  ManualExecutor executor;
  std::atomic<bool> resumed{false};

  auto runner = RunTask(LongSleep(context, resumed), executor);
  executor.RunAll();
  ASSERT_FALSE(runner->Done());

  EXPECT_TRUE(context->RequestStop());
  EXPECT_EQ(executor.Pending(), 1U);
  executor.RunAll();

  EXPECT_TRUE(runner->Done());
  EXPECT_TRUE(resumed.load(std::memory_order_acquire));
  EXPECT_EQ(runner->Exception(), nullptr);
}

}  // namespace
}  // namespace coroutine
}  // namespace cyber
