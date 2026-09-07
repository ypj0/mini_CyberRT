#include "scheduler/scheduler.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "data/data_dispatcher.h"
#include "coroutine/thread_pool_executor.h"
#include "scheduler/data_processor.h"

namespace cyber {
namespace scheduler {
namespace {

coroutine::Task<void> ImmediateTask(std::atomic<bool>& ran) {
  ran.store(true, std::memory_order_release);
  co_return;
}

coroutine::Task<void> ThrowingTask() {
  throw std::runtime_error("processor failed");
  co_return;
}

coroutine::Task<void> RunningTask(
    std::atomic<bool>& started, std::atomic<bool>& release,
    std::atomic<bool>& finished) {
  started.store(true, std::memory_order_release);
  while (!release.load(std::memory_order_acquire)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  finished.store(true, std::memory_order_release);
  co_return;
}

TEST(SchedulerTest, RunsTaskAndRemovesCompletedEntry) {
  coroutine::ManualExecutor executor;
  Scheduler scheduler(executor);
  std::atomic<bool> ran{false};

  auto handle = scheduler.CreateTask(
      "immediate", [&](std::shared_ptr<coroutine::TaskContext>) {
        return ImmediateTask(ran);
      });

  EXPECT_TRUE(handle.Valid());
  EXPECT_EQ(scheduler.TaskCount(), 1U);
  executor.RunAll();

  EXPECT_TRUE(ran.load(std::memory_order_acquire));
  EXPECT_TRUE(handle.Done());
  EXPECT_EQ(scheduler.TaskCount(), 0U);
  EXPECT_FALSE(scheduler.FindTask(handle.id()).has_value());
}

TEST(SchedulerTest, DataProcessorHandlesMessagesAndGracefulStop) {
  constexpr std::uint64_t kChannel = 9701;
  coroutine::ManualExecutor executor;
  Scheduler scheduler(executor);
  auto visitor = std::make_shared<data::DataVisitor<int>>(kChannel, 4);
  std::atomic<int> received{0};

  auto handle = scheduler.CreateTask(
      "processor",
      [visitor, &received](
          std::shared_ptr<coroutine::TaskContext> context) {
        return RunDataProcessor(
            visitor, std::move(context),
            [&received](const std::shared_ptr<int>& message) {
              received.store(*message, std::memory_order_release);
            });
      });

  executor.RunAll();
  ASSERT_FALSE(handle.Done());

  ASSERT_TRUE(data::DataDispatcher<int>::Instance()->Dispatch(
      kChannel, std::make_shared<int>(51)));
  executor.RunAll();
  EXPECT_EQ(received.load(std::memory_order_acquire), 51);
  ASSERT_FALSE(handle.Done());

  EXPECT_TRUE(scheduler.StopTask(handle.id()));
  executor.RunAll();

  EXPECT_TRUE(handle.Done());
  EXPECT_TRUE(handle.StopRequested());
  EXPECT_FALSE(handle.Cancelled());
  EXPECT_EQ(scheduler.TaskCount(), 0U);
}

TEST(SchedulerTest, StopAllWakesEveryDataProcessor) {
  constexpr std::uint64_t kChannel0 = 9710;
  constexpr std::uint64_t kChannel1 = 9711;
  coroutine::ManualExecutor executor;
  Scheduler scheduler(executor);
  auto visitor0 = std::make_shared<data::DataVisitor<int>>(kChannel0, 2);
  auto visitor1 = std::make_shared<data::DataVisitor<int>>(kChannel1, 2);

  auto make_processor = [&](auto visitor) {
    return scheduler.CreateTask(
        "processor",
        [visitor](std::shared_ptr<coroutine::TaskContext> context) {
          return RunDataProcessor(
              visitor, std::move(context),
              [](const std::shared_ptr<int>&) {});
        });
  };
  auto handle0 = make_processor(visitor0);
  auto handle1 = make_processor(visitor1);

  executor.RunAll();
  EXPECT_EQ(scheduler.StopAll(), 2U);
  executor.RunAll();

  EXPECT_TRUE(handle0.Done());
  EXPECT_TRUE(handle1.Done());
  EXPECT_EQ(scheduler.TaskCount(), 0U);
}

TEST(SchedulerTest, MultichannelDataProcessorUsesLatestFusion) {
  constexpr std::uint64_t kPrimary = 9715;
  constexpr std::uint64_t kSecondary = 9716;
  coroutine::ManualExecutor executor;
  Scheduler scheduler(executor);
  std::vector<data::VisitorConfig> configs{
      {kPrimary, 2},
      {kSecondary, 2},
  };
  auto visitor =
      std::make_shared<data::DataVisitor<int, std::string>>(configs);
  std::atomic<int> received_number{0};
  std::string received_text;

  auto handle = scheduler.CreateTask(
      "multichannel",
      [visitor, &received_number, &received_text](
          std::shared_ptr<coroutine::TaskContext> context) {
        return RunDataProcessor(
            visitor, std::move(context),
            [&received_number, &received_text](
                const std::shared_ptr<int>& number,
                const std::shared_ptr<std::string>& text) {
              received_number.store(*number, std::memory_order_release);
              received_text = *text;
            });
      });
  executor.RunAll();

  EXPECT_FALSE(data::DataDispatcher<std::string>::Instance()->Dispatch(
      kSecondary, std::make_shared<std::string>("fusion")));
  ASSERT_TRUE(data::DataDispatcher<int>::Instance()->Dispatch(
      kPrimary, std::make_shared<int>(8)));
  executor.RunAll();

  EXPECT_EQ(received_number.load(std::memory_order_acquire), 8);
  EXPECT_EQ(received_text, "fusion");

  EXPECT_TRUE(scheduler.StopTask(handle.id()));
  executor.RunAll();
  EXPECT_TRUE(handle.Done());
}

TEST(SchedulerTest, CancelTaskForceStopsSuspendedProcessor) {
  constexpr std::uint64_t kChannel = 9720;
  coroutine::ManualExecutor executor;
  Scheduler scheduler(executor);
  auto visitor = std::make_shared<data::DataVisitor<int>>(kChannel, 2);

  auto handle = scheduler.CreateTask(
      "processor",
      [visitor](std::shared_ptr<coroutine::TaskContext> context) {
        return RunDataProcessor(
            visitor, std::move(context),
            [](const std::shared_ptr<int>&) {});
      });
  executor.RunAll();

  EXPECT_TRUE(scheduler.CancelTask(handle.id()));
  executor.RunAll();

  EXPECT_TRUE(handle.Done());
  EXPECT_TRUE(handle.Cancelled());
  EXPECT_EQ(scheduler.TaskCount(), 0U);
}

TEST(SchedulerTest, CancelWaitsUntilRunningResumeReturns) {
  base::ThreadPool pool(1, 16);
  coroutine::ThreadPoolExecutor executor(pool);
  Scheduler scheduler(executor);
  std::atomic<bool> started{false};
  std::atomic<bool> release{false};
  std::atomic<bool> finished{false};

  auto handle = scheduler.CreateTask(
      "running",
      [&](std::shared_ptr<coroutine::TaskContext>) {
        return RunningTask(started, release, finished);
      });
  ASSERT_TRUE(handle.WaitFor(std::chrono::milliseconds(20)) == false);
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (!started.load(std::memory_order_acquire) &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  ASSERT_TRUE(started.load(std::memory_order_acquire));

  handle.Cancel();
  EXPECT_TRUE(handle.Cancelled());
  EXPECT_FALSE(handle.Done());

  release.store(true, std::memory_order_release);
  ASSERT_TRUE(handle.WaitFor(std::chrono::seconds(1)));
  EXPECT_TRUE(handle.Done());
  EXPECT_TRUE(finished.load(std::memory_order_acquire));

  const auto cleanup_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(1);
  while (scheduler.TaskCount() != 0U &&
         std::chrono::steady_clock::now() < cleanup_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  EXPECT_EQ(scheduler.TaskCount(), 0U);
}

TEST(SchedulerTest, KeepsExceptionInReturnedHandleAfterCleanup) {
  coroutine::ManualExecutor executor;
  Scheduler scheduler(executor);

  auto handle = scheduler.CreateTask(
      "throwing", [](std::shared_ptr<coroutine::TaskContext>) {
        return ThrowingTask();
      });
  executor.RunAll();

  EXPECT_TRUE(handle.Done());
  EXPECT_NE(handle.Exception(), nullptr);
  EXPECT_EQ(scheduler.TaskCount(), 0U);
}

TEST(SchedulerTest, DestructorCancelsStillWaitingTasks) {
  constexpr std::uint64_t kChannel = 9730;
  coroutine::ManualExecutor executor;
  auto visitor = std::make_shared<data::DataVisitor<int>>(kChannel, 2);
  TaskHandle handle;

  {
    Scheduler scheduler(executor);
    handle = scheduler.CreateTask(
        "processor",
        [visitor](std::shared_ptr<coroutine::TaskContext> context) {
          return RunDataProcessor(
              visitor, std::move(context),
              [](const std::shared_ptr<int>&) {});
        });
    executor.RunAll();
  }
  executor.RunAll();

  EXPECT_TRUE(handle.Done());
  EXPECT_TRUE(handle.Cancelled());
  EXPECT_TRUE(handle.StopRequested());
}

}  // namespace
}  // namespace scheduler
}  // namespace cyber
