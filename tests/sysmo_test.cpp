#include "sysmo/sysmo.h"

#include <gtest/gtest.h>

#include <chrono>
#include <future>
#include <string>

#include "config/scheduler_conf.h"
#include "task/task_manager.h"

namespace cyber {
namespace {

using namespace std::chrono_literals;

TEST(SysMoTest, ReportsSchedulerGroupAndQueueSnapshots) {
  config::SchedulerConf configuration;
  configuration.policy = "classic";
  configuration.default_proc_num = 1;
  configuration.max_task_queue_size = 8;
  TaskManager manager(configuration);

  std::promise<void> started;
  std::promise<void> release;
  auto release_future = release.get_future().share();
  auto blocker = manager.Enqueue([&] {
    started.set_value();
    release_future.wait();
  });
  started.get_future().wait();
  auto queued = manager.Enqueue([] { return 7; });

  SysMo* sysmo = SysMo::Instance();
  ASSERT_NE(sysmo, nullptr);
  const std::string status =
      sysmo->CheckSchedulerStatus(&manager);
  EXPECT_NE(status.find("pid="), std::string::npos);
  EXPECT_NE(status.find("rss_bytes="), std::string::npos);
  EXPECT_NE(status.find("scheduler_policy=classic"), std::string::npos);
  EXPECT_NE(status.find("workers=1"), std::string::npos);
  EXPECT_NE(status.find("busy=1"), std::string::npos);
  EXPECT_NE(status.find("queued=1"), std::string::npos);
  EXPECT_NE(status.find("group[default_grp]=1/1"), std::string::npos);

  release.set_value();
  blocker.get();
  EXPECT_EQ(queued.get(), 7);
}

TEST(SysMoTest, ReadsProcessMetricsAndCanRunPeriodicThread) {
  EXPECT_GT(SysMo::ResidentBytes(), 0U);
  EXPECT_GT(SysMo::ThreadCount(), 0U);

  SysMo* sysmo = SysMo::Instance();
  ASSERT_NE(sysmo, nullptr);
  EXPECT_TRUE(sysmo->ForceStart(10));
  EXPECT_EQ(sysmo->interval_ms(), 10);
  sysmo->Shutdown();
  sysmo->Shutdown();
  EXPECT_FALSE(sysmo->ForceStart(10));
}

TEST(SysMoTest, MissingTaskManagerDoesNotCreateOne) {
  SysMo* sysmo = SysMo::Instance();
  ASSERT_NE(sysmo, nullptr);
  const std::string status = sysmo->CheckSchedulerStatus();
  EXPECT_NE(status.find("scheduler=not_created"), std::string::npos);
  EXPECT_EQ(TaskManager::Instance(false), nullptr);
}

}  // namespace
}  // namespace cyber
