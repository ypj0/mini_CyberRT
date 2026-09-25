#include "config/conf_parse.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "binary.h"
#include "common/environment.h"
#include "common/file.h"
#include "common/global_data.h"
#include "common/util.h"

namespace cyber {
namespace {

std::string TempPath(const std::string& name) {
  return "/tmp/cyber_config_" + std::to_string(::getpid()) + "_" +
         name;
}

TEST(ConfigTest, ParsesSchedulerClassicChoreographyAndTransport) {
  const std::string content = R"({
    "scheduler_conf": {
      "policy": "classic",
      "routine_num": 128,
      "default_proc_num": 4,
      "max_task_queue_size": 2048,
      "process_level_cpuset": "0-3",
      "threads": [
        {"name": "shm", "cpuset": "2", "policy": "SCHED_FIFO", "prio": 10}
      ],
      "classic_conf": {
        "groups": [
          {
            "name": "control",
            "processor_num": 2,
            "affinity": "range",
            "cpuset": "0-1",
            "processor_policy": "SCHED_OTHER",
            "processor_prio": 0,
            "tasks": [
              {"name": "planning", "prio": 9, "group_name": "control"}
            ]
          }
        ]
      },
      "choreography_conf": {
        "choreography_processor_num": 2,
        "choreography_cpuset": "2-3",
        "pool_processor_num": 1,
        "pool_cpuset": "4",
        "tasks": [
          {"name": "pipeline", "processor": 1, "prio": 7}
        ]
      }
    },
    "transport_conf": {
      "mode": "shm",
      "shm_conf": {
        "notifier_type": "condition",
        "shm_type": "posix",
        "shm_locator": {"ip": "239.1.2.3", "port": 9000}
      },
      "communication_mode": {
        "same_proc": 1,
        "diff_proc": 2,
        "diff_host": 3
      }
    }
  })";

  config::CmwConfig parsed;
  ASSERT_TRUE(config::GetCmwConfFromString(content, &parsed));

  EXPECT_EQ(parsed.scheduler_conf.policy, "classic");
  EXPECT_EQ(parsed.scheduler_conf.routine_num, 128U);
  EXPECT_EQ(parsed.scheduler_conf.default_proc_num, 4U);
  EXPECT_EQ(parsed.scheduler_conf.max_task_queue_size, 2048U);
  ASSERT_EQ(parsed.scheduler_conf.threads.size(), 1U);
  EXPECT_EQ(parsed.scheduler_conf.threads[0].prio, 10);

  ASSERT_EQ(
      parsed.scheduler_conf.classic_conf.groups.size(), 1U);
  const auto& group =
      parsed.scheduler_conf.classic_conf.groups[0];
  EXPECT_EQ(group.name, "control");
  ASSERT_EQ(group.tasks.size(), 1U);
  EXPECT_EQ(group.tasks[0].name, "planning");
  EXPECT_EQ(group.tasks[0].prio, 9U);

  const auto& choreography =
      parsed.scheduler_conf.choreography_conf;
  EXPECT_EQ(choreography.choreography_processor_num, 2U);
  EXPECT_EQ(choreography.pool_processor_num, 1U);
  ASSERT_EQ(choreography.tasks.size(), 1U);
  EXPECT_EQ(choreography.tasks[0].processor, 1U);

  EXPECT_EQ(
      parsed.transport_conf.mode,
      config::OptionalMode::kShm);
  EXPECT_EQ(
      parsed.transport_conf.shm_conf.shm_locator.port, 9000U);
  EXPECT_EQ(
      parsed.transport_conf.communication_mode.same_proc,
      config::OptionalMode::kIntraProcess);
  EXPECT_EQ(
      parsed.transport_conf.communication_mode.diff_proc,
      config::OptionalMode::kShm);
  EXPECT_EQ(
      parsed.transport_conf.communication_mode.diff_host,
      config::OptionalMode::kRtps);
}

TEST(ConfigTest, RejectsMalformedOrMissingFilesWithoutPartialUpdate) {
  config::CmwConfig output;
  output.scheduler_conf.default_proc_num = 77;
  EXPECT_FALSE(config::GetCmwConfFromString("{broken", &output));
  EXPECT_FALSE(config::GetCmwConfFromString("[]", &output));
  EXPECT_EQ(output.scheduler_conf.default_proc_num, 77U);
  EXPECT_FALSE(config::GetCmwConfFromString(
      R"({"scheduler_conf":{"policy":"classic"}})", nullptr));
  EXPECT_FALSE(config::GetCmwConfFromFile(
      "/definitely/missing/config.json", &output));
  EXPECT_FALSE(config::GetCmwConfFromFile("", &output));
}

TEST(ConfigTest, ReadsFileAndUpdatesGlobalDataAtomically) {
  const std::string path = TempPath("cmw.pb.conf");
  {
    std::ofstream output(path, std::ios::trunc);
    ASSERT_TRUE(output.is_open());
    output << R"({
      "scheduler_conf": {
        "policy": "classic",
        "default_proc_num": 3,
        "max_task_queue_size": 64
      }
    })";
  }

  auto* global = common::GlobalData::Instance();
  ASSERT_NE(global, nullptr);
  ASSERT_TRUE(global->LoadConfigFile(path));
  EXPECT_EQ(global->Config().scheduler_conf.default_proc_num, 3U);
  EXPECT_EQ(
      global->Config().scheduler_conf.max_task_queue_size, 64U);

  EXPECT_FALSE(global->LoadConfigFile("/missing/config.json"));
  EXPECT_EQ(global->Config().scheduler_conf.default_proc_num, 3U);
  (void)std::remove(path.c_str());
}

TEST(CommonUtilityTest, HandlesPathsEnvironmentAndIntegerParsing) {
  EXPECT_EQ(common::GetFileName("/a/b/file.txt"), "file.txt");
  EXPECT_EQ(
      common::GetFileName("/a/b/file.txt", true), "file");
  EXPECT_EQ(common::GetFileName(".profile", true), ".profile");
  EXPECT_EQ(common::GetFileName("/a.v1/file"), "file");
  EXPECT_EQ(
      common::GetAbsolutePath("/root", "conf/file"),
      "/root/conf/file");
  EXPECT_EQ(
      common::GetAbsolutePath("/root/", "conf/file"),
      "/root/conf/file");
  EXPECT_EQ(
      common::GetAbsolutePath("/root", "/absolute"),
      "/absolute");

  EXPECT_EQ(
      common::Hash("abc"), 0xE71FA2190541574BULL);
  EXPECT_EQ(common::ToInt<int>("-42", 0), -42);
  EXPECT_EQ(common::ToInt<int>("42x", 7), 7);
  EXPECT_EQ(common::ToInt<int>("", 9), 9);

  const char* old_value = std::getenv("CMW_PATH");
  const std::string saved =
      old_value == nullptr ? std::string() : std::string(old_value);
  ::setenv("CMW_PATH", "/tmp/cmw-root", 1);
  EXPECT_EQ(common::WorkRoot(), "/tmp/cmw-root");
  if (old_value == nullptr) {
    ::unsetenv("CMW_PATH");
  } else {
    ::setenv("CMW_PATH", saved.c_str(), 1);
  }
}

TEST(CommonUtilityTest, StoresProcessBinaryNameThreadSafely) {
  binary::SetName("mini_cyberrt_test");
  EXPECT_EQ(binary::GetName(), "mini_cyberrt_test");
}

}  // namespace
}  // namespace cyber
