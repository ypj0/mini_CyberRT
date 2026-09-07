#include "data/data_wait.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "coroutine/sync_wait.h"
#include "coroutine/task_runner.h"
#include "coroutine/thread_pool_executor.h"

namespace cyber {
namespace data {
namespace {

coroutine::Task<void> ReceiveOne(
    std::shared_ptr<DataVisitor<int>> visitor,
    std::atomic<int>& received) {
  while (true) {
    auto message = co_await WaitForData(*visitor);
    if (message) {
      received.store(**message, std::memory_order_release);
      co_return;
    }
  }
}

coroutine::Task<void> ReceivePair(
    std::shared_ptr<DataVisitor<int, std::string>> visitor,
    std::atomic<int>& received_int, std::string& received_string) {
  while (true) {
    auto messages = co_await WaitForData(*visitor);
    if (messages) {
      auto& [number, text] = *messages;
      received_int.store(*number, std::memory_order_release);
      received_string = *text;
      co_return;
    }
  }
}

coroutine::Task<void> WaitWithoutRunner(
    std::shared_ptr<DataVisitor<int>> visitor) {
  (void)co_await WaitForData(*visitor);
}

coroutine::Task<void> WaitInChildTask(
    std::shared_ptr<DataVisitor<int>> visitor,
    std::atomic<int>& received) {
  co_await ReceiveOne(std::move(visitor), received);
}

TEST(DataWaitTest, ResumesTaskAfterDataNotification) {
  constexpr std::uint64_t kChannel = 9601;
  auto visitor =
      std::make_shared<DataVisitor<int>>(kChannel, 4);
  std::atomic<int> received{0};
  coroutine::ManualExecutor executor;

  auto runner =
      coroutine::RunTask(ReceiveOne(visitor, received), executor);
  executor.RunAll();
  EXPECT_FALSE(runner->Done());

  ASSERT_TRUE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel, std::make_shared<int>(42)));
  EXPECT_EQ(executor.Pending(), 1U);

  executor.RunAll();
  EXPECT_TRUE(runner->Done());
  EXPECT_EQ(received.load(std::memory_order_acquire), 42);
}

TEST(DataWaitTest, ConsumesAlreadyAvailableDataWithoutSuspending) {
  constexpr std::uint64_t kChannel = 9602;
  auto visitor =
      std::make_shared<DataVisitor<int>>(kChannel, 4);
  std::atomic<int> received{0};
  coroutine::ManualExecutor executor;

  auto runner =
      coroutine::RunTask(ReceiveOne(visitor, received), executor);
  // 任务尚未被 Executor 恢复时数据先到。await_ready 会直接 TryFetch 成功。
  ASSERT_TRUE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel, std::make_shared<int>(7)));

  executor.RunAll();
  EXPECT_TRUE(runner->Done());
  EXPECT_EQ(received.load(std::memory_order_acquire), 7);
}

TEST(DataWaitTest, WaitsForMultichannelFusion) {
  constexpr std::uint64_t kPrimary = 9611;
  constexpr std::uint64_t kSecondary = 9612;
  std::vector<VisitorConfig> configs{
      {kPrimary, 4},
      {kSecondary, 4},
  };
  auto visitor = std::make_shared<
      DataVisitor<int, std::string>>(configs);
  std::atomic<int> received_int{0};
  std::string received_string;
  coroutine::ManualExecutor executor;

  auto runner = coroutine::RunTask(
      ReceivePair(visitor, received_int, received_string), executor);
  executor.RunAll();
  EXPECT_FALSE(runner->Done());

  EXPECT_FALSE(DataDispatcher<std::string>::Instance()->Dispatch(
      kSecondary, std::make_shared<std::string>("latest")));
  EXPECT_EQ(executor.Pending(), 0U);

  ASSERT_TRUE(DataDispatcher<int>::Instance()->Dispatch(
      kPrimary, std::make_shared<int>(12)));
  EXPECT_EQ(executor.Pending(), 1U);

  executor.RunAll();
  EXPECT_TRUE(runner->Done());
  EXPECT_EQ(received_int.load(std::memory_order_acquire), 12);
  EXPECT_EQ(received_string, "latest");
}

TEST(DataWaitTest, RunsThroughThreadPoolExecutor) {
  constexpr std::uint64_t kChannel = 9621;
  auto visitor =
      std::make_shared<DataVisitor<int>>(kChannel, 4);
  std::atomic<int> received{0};
  base::ThreadPool pool(1, 64);
  coroutine::ThreadPoolExecutor executor(pool);

  auto runner =
      coroutine::RunTask(ReceiveOne(visitor, received), executor);
  ASSERT_TRUE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel, std::make_shared<int>(88)));

  ASSERT_TRUE(runner->WaitFor(std::chrono::seconds(1)));
  EXPECT_EQ(received.load(std::memory_order_acquire), 88);
  EXPECT_EQ(runner->Exception(), nullptr);
}

TEST(DataWaitTest, PropagatesResumeHandleThroughNestedTask) {
  constexpr std::uint64_t kChannel = 9625;
  auto visitor =
      std::make_shared<DataVisitor<int>>(kChannel, 4);
  std::atomic<int> received{0};
  coroutine::ManualExecutor executor;

  auto runner = coroutine::RunTask(
      WaitInChildTask(visitor, received), executor);
  executor.RunAll();
  EXPECT_FALSE(runner->Done());

  ASSERT_TRUE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel, std::make_shared<int>(99)));
  executor.RunAll();

  EXPECT_TRUE(runner->Done());
  EXPECT_EQ(received.load(std::memory_order_acquire), 99);
}

TEST(DataWaitTest, SyncWaitRejectsAnExternalWait) {
  constexpr std::uint64_t kChannel = 9631;
  auto visitor =
      std::make_shared<DataVisitor<int>>(kChannel, 2);
  auto task = WaitWithoutRunner(visitor);

  EXPECT_THROW(coroutine::SyncWait(std::move(task)), std::runtime_error);
}

TEST(DataWaitTest, DroppingRunnerCancelsSuspendedTask) {
  constexpr std::uint64_t kChannel = 9641;
  auto visitor =
      std::make_shared<DataVisitor<int>>(kChannel, 2);
  std::atomic<int> received{0};
  coroutine::ManualExecutor executor;

  auto runner =
      coroutine::RunTask(ReceiveOne(visitor, received), executor);
  executor.RunAll();
  ASSERT_FALSE(runner->Done());

  // 释放 runner 会销毁仍处于挂起状态的协程。后续通知只能拿到失效的 weak_ptr。
  runner.reset();
  EXPECT_TRUE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel, std::make_shared<int>(1)));
  executor.RunAll();

  EXPECT_EQ(received.load(std::memory_order_acquire), 0);
}

}  // namespace
}  // namespace data
}  // namespace cyber
