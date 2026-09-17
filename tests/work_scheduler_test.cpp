#include "scheduler/work_scheduler.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace cyber {
namespace scheduler {
namespace {

using namespace std::chrono_literals;

config::SchedulerConf MakeClassicConfig(
    const std::vector<config::SchedGroup>& groups) {
  config::SchedulerConf configuration;
  configuration.policy = "classic";
  configuration.max_task_queue_size = 16;
  configuration.classic_conf.groups = groups;
  return configuration;
}

config::SchedulerConf MakeChoreographyConfig() {
  config::SchedulerConf configuration;
  configuration.policy = "choreography";
  configuration.max_task_queue_size = 16;
  configuration.choreography_conf.choreography_processor_num = 2;
  configuration.choreography_conf.pool_processor_num = 1;
  configuration.choreography_conf.tasks = {
      config::ChoreographyTask{"alpha", 0, 0},
      config::ChoreographyTask{"beta", 1, 0},
  };
  return configuration;
}

TEST(WorkSchedulerTest, ClassicRunsHigherPriorityFirst) {
  config::SchedGroup group;
  group.name = "control";
  group.processor_num = 1;
  group.tasks = {
      config::ClassicTask{"low", 1, ""},
      config::ClassicTask{"high", 9, ""},
  };
  WorkScheduler scheduler(MakeClassicConfig({group}));

  std::promise<void> blocker_started;
  std::promise<void> release_blocker;
  auto release_future = release_blocker.get_future().share();
  auto blocker = scheduler.Submit("blocker", [&] {
    blocker_started.set_value();
    release_future.wait();
  });
  blocker_started.get_future().wait();

  std::mutex order_mutex;
  std::vector<std::string> order;
  auto low = scheduler.Submit("low", [&] {
    std::lock_guard<std::mutex> lock(order_mutex);
    order.emplace_back("low");
  });
  auto high = scheduler.Submit("high", [&] {
    std::lock_guard<std::mutex> lock(order_mutex);
    order.emplace_back("high");
  });

  release_blocker.set_value();
  blocker.get();
  low.get();
  high.get();

  ASSERT_EQ(order.size(), 2U);
  EXPECT_EQ(order[0], "high");
  EXPECT_EQ(order[1], "low");
}

TEST(WorkSchedulerTest, ClassicSamePriorityIsFifo) {
  config::SchedGroup group;
  group.name = "control";
  group.processor_num = 1;
  group.tasks = {
      config::ClassicTask{"first", 3, ""},
      config::ClassicTask{"second", 3, ""},
  };
  WorkScheduler scheduler(MakeClassicConfig({group}));

  std::promise<void> started;
  std::promise<void> release;
  auto release_future = release.get_future().share();
  auto blocker = scheduler.Submit("blocker", [&] {
    started.set_value();
    release_future.wait();
  });
  started.get_future().wait();

  std::mutex mutex;
  std::vector<std::string> order;
  auto first = scheduler.Submit("first", [&] {
    std::lock_guard<std::mutex> lock(mutex);
    order.emplace_back("first");
  });
  auto second = scheduler.Submit("second", [&] {
    std::lock_guard<std::mutex> lock(mutex);
    order.emplace_back("second");
  });

  release.set_value();
  blocker.get();
  first.get();
  second.get();

  EXPECT_EQ(order, (std::vector<std::string>{"first", "second"}));
}

TEST(WorkSchedulerTest, ClassicGroupsUseIndependentWorkersAndFirstIsDefault) {
  config::SchedGroup group_a;
  group_a.name = "group_a";
  group_a.processor_num = 1;
  group_a.tasks = {
      config::ClassicTask{"block_a", 0, ""},
      config::ClassicTask{"after_a", 0, ""},
  };
  config::SchedGroup group_b;
  group_b.name = "group_b";
  group_b.processor_num = 1;
  group_b.tasks = {
      config::ClassicTask{"work_b", 0, ""},
  };
  WorkScheduler scheduler(
      MakeClassicConfig({group_a, group_b}));

  std::promise<void> started;
  std::promise<void> release;
  auto release_future = release.get_future().share();
  auto blocker = scheduler.Submit("block_a", [&] {
    started.set_value();
    release_future.wait();
  });
  started.get_future().wait();

  // group_a 的唯一线程被占用时，group_b 仍必须独立完成任务。
  auto group_a_task = scheduler.Submit(
      "after_a", [] { return std::this_thread::get_id(); });
  auto group_b_task = scheduler.Submit(
      "work_b", [] { return std::this_thread::get_id(); });
  ASSERT_EQ(group_b_task.wait_for(1s), std::future_status::ready);
  const auto group_b_thread = group_b_task.get();

  // 未配置名称进入第一个 classic group，因此此时也应在 group_a 排队。
  auto default_task = scheduler.Submit(
      "unknown", [] { return std::this_thread::get_id(); });
  EXPECT_EQ(default_task.wait_for(30ms), std::future_status::timeout);

  release.set_value();
  blocker.get();
  const auto group_a_thread = group_a_task.get();
  const auto default_thread = default_task.get();
  EXPECT_NE(group_a_thread, group_b_thread);
  EXPECT_EQ(default_thread, group_a_thread);
}

TEST(WorkSchedulerTest, ChoreographyPinsTasksToConfiguredProcessor) {
  WorkScheduler scheduler(MakeChoreographyConfig());

  auto alpha0 = scheduler.Submit(
      "alpha", [] { return std::this_thread::get_id(); });
  auto alpha1 = scheduler.Submit(
      "alpha", [] { return std::this_thread::get_id(); });
  auto beta = scheduler.Submit(
      "beta", [] { return std::this_thread::get_id(); });
  auto pooled = scheduler.Submit(
      "not_configured", [] { return std::this_thread::get_id(); });

  ASSERT_EQ(alpha0.wait_for(1s), std::future_status::ready);
  ASSERT_EQ(alpha1.wait_for(1s), std::future_status::ready);
  ASSERT_EQ(beta.wait_for(1s), std::future_status::ready);
  ASSERT_EQ(pooled.wait_for(1s), std::future_status::ready);

  const auto alpha_thread = alpha0.get();
  const auto second_alpha_thread = alpha1.get();
  const auto beta_thread = beta.get();
  const auto pool_thread = pooled.get();
  EXPECT_EQ(second_alpha_thread, alpha_thread);
  EXPECT_NE(beta_thread, alpha_thread);
  EXPECT_NE(pool_thread, alpha_thread);
  EXPECT_NE(pool_thread, beta_thread);
}

TEST(WorkSchedulerTest, QueueCapacityAppliesBackpressure) {
  config::SchedulerConf configuration = MakeClassicConfig({});
  configuration.default_proc_num = 1;
  configuration.max_task_queue_size = 1;
  WorkScheduler scheduler(configuration);

  std::promise<void> blocker_started;
  std::promise<void> release_blocker;
  auto release_future = release_blocker.get_future().share();
  auto blocker = scheduler.Submit("blocker", [&] {
    blocker_started.set_value();
    release_future.wait();
  });
  blocker_started.get_future().wait();

  // worker 正在执行 blocker；队列容量为 1，所以第二次提交只占满队列，
  // 第三次提交必须阻塞在 Submit 内，直到 blocker 完成并腾出槽位。
  auto queued = scheduler.Submit("queued", [] { return 2; });
  ASSERT_TRUE(queued.valid());

  std::atomic<bool> third_returned{false};
  std::future<int> third;
  std::thread producer([&] {
    third = scheduler.Submit("third", [] { return 3; });
    third_returned.store(true, std::memory_order_release);
  });

  const auto deadline = std::chrono::steady_clock::now() + 50ms;
  while (!third_returned.load(std::memory_order_acquire) &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::yield();
  }
  EXPECT_FALSE(third_returned.load(std::memory_order_acquire));

  release_blocker.set_value();
  producer.join();
  blocker.get();
  EXPECT_EQ(queued.get(), 2);
  ASSERT_TRUE(third.valid());
  EXPECT_EQ(third.get(), 3);
}

TEST(WorkSchedulerTest, ForwardsResultExceptionAndMoveOnlyValues) {
  WorkScheduler scheduler(MakeClassicConfig({}));

  auto value = scheduler.Submit("value", [](int lhs, int rhs) {
    return lhs + rhs;
  }, 7, 8);
  EXPECT_EQ(value.get(), 15);

  auto move_only = scheduler.Submit(
      "move", [](std::unique_ptr<int> input) { return *input; },
      std::make_unique<int>(42));
  EXPECT_EQ(move_only.get(), 42);

  auto throwing = scheduler.Submit("throwing", []() -> int {
    throw std::runtime_error("worker failure");
  });
  EXPECT_THROW(throwing.get(), std::runtime_error);
}

TEST(WorkSchedulerTest, ShutdownDrainsAcceptedTasksAndRejectsNewTasks) {
  config::SchedGroup group;
  group.name = "control";
  group.processor_num = 1;
  WorkScheduler scheduler(MakeClassicConfig({group}));

  std::promise<void> started;
  std::promise<void> release;
  auto release_future = release.get_future().share();
  auto blocker = scheduler.Submit("blocker", [&] {
    started.set_value();
    release_future.wait();
  });
  started.get_future().wait();

  std::atomic<bool> drained{false};
  auto queued = scheduler.Submit("queued", [&] {
    drained.store(true, std::memory_order_release);
  });
  ASSERT_TRUE(queued.valid());

  std::thread shutdown_thread([&] { scheduler.Shutdown(); });
  std::this_thread::sleep_for(20ms);
  release.set_value();
  shutdown_thread.join();

  blocker.get();
  queued.get();
  EXPECT_TRUE(drained.load(std::memory_order_acquire));

  auto rejected = scheduler.Submit("rejected", [] { return 1; });
  EXPECT_FALSE(rejected.valid());
  scheduler.Shutdown();
}

TEST(WorkSchedulerTest, ReportsConfiguredWorkerCount) {
  config::SchedulerConf configuration =
      MakeChoreographyConfig();
  configuration.choreography_conf.choreography_processor_num = 3;
  configuration.choreography_conf.pool_processor_num = 2;
  WorkScheduler scheduler(configuration);
  EXPECT_EQ(scheduler.WorkerCount(), 5U);
}

}  // namespace
}  // namespace scheduler
}  // namespace cyber
