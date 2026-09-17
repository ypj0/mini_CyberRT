#pragma once

#ifndef CYBER_CONFIG_SCHEDULER_CONF_H_
#define CYBER_CONFIG_SCHEDULER_CONF_H_

#include <cstdint>
#include <string>
#include <vector>

namespace cyber {
namespace config {

struct InnerThread {
  std::string name;
  std::string cpuset;
  std::string policy;
  int32_t prio = 0;
};

struct ClassicTask {
  std::string name;
  std::uint32_t prio = 0;
  std::string group_name;
};

struct SchedGroup {
  std::string name = "default_grp";
  std::uint32_t processor_num = 2;
  std::string affinity;
  std::string cpuset;
  std::string processor_policy;
  int32_t processor_prio = 0;
  std::vector<ClassicTask> tasks;
};

struct ClassicConf {
  std::vector<SchedGroup> groups;
};

struct ChoreographyTask {
  std::string name;
  std::uint32_t processor = 0;
  std::uint32_t prio = 0;
};

struct ChoreographyConf {
  std::uint32_t choreography_processor_num = 0;
  std::string choreography_affinity;
  std::string choreography_processor_policy;
  int32_t choreography_processor_prio = 0;
  std::string choreography_cpuset;
  std::uint32_t pool_processor_num = 2;
  std::string pool_affinity;
  std::string pool_processor_policy;
  std::int32_t pool_processor_prio = 0;
  std::string pool_cpuset;
  std::vector<ChoreographyTask> tasks;
};

/**
 * @brief 对齐 CMW SchedulerConf 的改进版配置。
 *
 * max_task_queue_size 是改进项：0 表示不做任务侧排队上限，非 0 时 Async
 * 阻塞等待空间，对应 CMW TaskManager 的 BlockWait 行为。
 */
struct SchedulerConf {
  std::string policy = "classic";
  std::uint32_t routine_num = 0;
  std::uint32_t default_proc_num = 2;
  std::uint32_t max_task_queue_size = 8192;
  std::string process_level_cpuset;
  std::vector<InnerThread> threads;
  ClassicConf classic_conf;
  ChoreographyConf choreography_conf;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_SCHEDULER_CONF_H_
