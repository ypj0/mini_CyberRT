#include "task/task_manager.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>

#include "task/task.h"

namespace cyber {
namespace {

config::SchedulerConf MakeConfig() {
  config::SchedulerConf configuration;
  configuration.policy = "classic";
  configuration.default_proc_num = 2;
  configuration.max_task_queue_size = 16;
  return configuration;
}

class Counter {
 public:
  int Add(int lhs, int rhs) const { return lhs + rhs; }
};

TEST(TaskManagerTest, RunsFunctionsAndReturnsFutureResults) {
  TaskManager manager(MakeConfig());
  Counter counter;

  auto function_future =
      manager.Enqueue([](int value) { return value * 2; }, 21);
  auto member_future =
      manager.Enqueue(&Counter::Add, &counter, 20, 22);

  ASSERT_TRUE(function_future.valid());
  ASSERT_TRUE(member_future.valid());
  EXPECT_EQ(function_future.get(), 42);
  EXPECT_EQ(member_future.get(), 42);
}

TEST(TaskManagerTest, SupportsMoveOnlyArgumentsAndReturns) {
  TaskManager manager(MakeConfig());

  auto future = manager.Enqueue(
      [](std::unique_ptr<int> value) {
        return std::make_unique<int>(*value + 1);
      },
      std::make_unique<int>(41));

  ASSERT_TRUE(future.valid());
  auto result = future.get();
  ASSERT_NE(result, nullptr);
  EXPECT_EQ(*result, 42);
}

TEST(TaskManagerTest, PropagatesExceptionsThroughFuture) {
  TaskManager manager(MakeConfig());

  auto future = manager.Enqueue([]() -> int {
    throw std::runtime_error("task failed");
  });

  ASSERT_TRUE(future.valid());
  EXPECT_THROW(future.get(), std::runtime_error);
}

TEST(TaskManagerTest, RoutesNamedTasksToConfiguredGroup) {
  config::SchedulerConf configuration = MakeConfig();
  config::SchedGroup group;
  group.name = "control";
  group.processor_num = 1;
  group.tasks = {
      config::ClassicTask{"controlled", 0, ""},
  };
  configuration.classic_conf.groups = {group};
  TaskManager manager(configuration);

  auto first = manager.EnqueueNamed(
      "controlled", [] { return std::this_thread::get_id(); });
  auto second = manager.EnqueueNamed(
      "controlled", [] { return std::this_thread::get_id(); });

  ASSERT_TRUE(first.valid());
  ASSERT_TRUE(second.valid());
  EXPECT_EQ(first.get(), second.get());
}

TEST(TaskManagerTest, RejectsTasksAfterShutdown) {
  TaskManager manager(MakeConfig());
  EXPECT_FALSE(manager.stopped());

  auto completed = manager.Enqueue([] { return 5; });
  ASSERT_TRUE(completed.valid());
  EXPECT_EQ(completed.get(), 5);

  manager.Shutdown();
  manager.Shutdown();
  EXPECT_TRUE(manager.stopped());

  auto rejected = manager.Enqueue([] { return 6; });
  EXPECT_FALSE(rejected.valid());
}

TEST(TaskManagerTest, CMWStyleAsyncHelperUsesProcessSingleton) {
  auto future = cyber::Async([](int value) { return value + 1; }, 41);
  ASSERT_TRUE(future.valid());
  EXPECT_EQ(future.get(), 42);
  EXPECT_NE(TaskManager::Instance(false), nullptr);
}

}  // namespace
}  // namespace cyber
