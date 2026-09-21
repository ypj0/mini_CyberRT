#include "config/conf_parse.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace cyber {
namespace config {
namespace {

using nlohmann::json;

std::string NormalizeMode(std::string value) {
  std::transform(
      value.begin(), value.end(), value.begin(),
      [](const unsigned char character) {
        return static_cast<char>(
            std::toupper(character));
      });
  return value;
}

OptionalMode ParseModeValue(const json& value,
                            const char* field_name) {
  if (value.is_number_integer()) {
    // 数字含义使用 CMW 枚举：0 HYBRID、1 INTRA、2 SHM、3 RTPS。
    switch (value.get<int>()) {
      case 0:
        return OptionalMode::kHybrid;
      case 1:
        return OptionalMode::kIntraProcess;
      case 2:
        return OptionalMode::kShm;
      case 3:
        return OptionalMode::kRtps;
      default:
        break;
    }
  } else if (value.is_string()) {
    const std::string mode =
        NormalizeMode(value.get<std::string>());
    if (mode == "HYBRID") {
      return OptionalMode::kHybrid;
    }
    if (mode == "INTRA" || mode == "INTRA_PROCESS" ||
        mode == "IN_PROCESS") {
      return OptionalMode::kIntraProcess;
    }
    if (mode == "SHM" || mode == "SHARED_MEMORY") {
      return OptionalMode::kShm;
    }
    if (mode == "RTPS" || mode == "DDS") {
      return OptionalMode::kRtps;
    }
  }

  throw std::invalid_argument(
      std::string("invalid transport mode for ") + field_name);
}

}  // namespace

void from_json(const json& value, InnerThread& thread) {
  if (!value.is_object()) {
    throw std::invalid_argument("InnerThread must be an object");
  }
  if (value.contains("name")) {
    value.at("name").get_to(thread.name);
  }
  if (value.contains("cpuset")) {
    value.at("cpuset").get_to(thread.cpuset);
  }
  if (value.contains("policy")) {
    value.at("policy").get_to(thread.policy);
  }
  if (value.contains("prio")) {
    value.at("prio").get_to(thread.prio);
  }
}

void from_json(const json& value, ClassicTask& task) {
  if (!value.is_object()) {
    throw std::invalid_argument("ClassicTask must be an object");
  }
  if (value.contains("name")) {
    value.at("name").get_to(task.name);
  }
  if (value.contains("prio")) {
    value.at("prio").get_to(task.prio);
  }
  if (value.contains("group_name")) {
    value.at("group_name").get_to(task.group_name);
  }
}

void from_json(const json& value, SchedGroup& group) {
  if (!value.is_object()) {
    throw std::invalid_argument("SchedGroup must be an object");
  }
  if (value.contains("name")) {
    value.at("name").get_to(group.name);
  }
  if (value.contains("processor_num")) {
    value.at("processor_num").get_to(group.processor_num);
  }
  if (value.contains("affinity")) {
    value.at("affinity").get_to(group.affinity);
  }
  if (value.contains("cpuset")) {
    value.at("cpuset").get_to(group.cpuset);
  }
  if (value.contains("processor_policy")) {
    value.at("processor_policy").get_to(group.processor_policy);
  }
  if (value.contains("processor_prio")) {
    value.at("processor_prio").get_to(group.processor_prio);
  }
  if (value.contains("tasks")) {
    group.tasks =
        value.at("tasks").get<std::vector<ClassicTask>>();
  }
}

void from_json(const json& value, ClassicConf& conf) {
  if (!value.is_object()) {
    throw std::invalid_argument("ClassicConf must be an object");
  }
  if (value.contains("groups")) {
    conf.groups =
        value.at("groups").get<std::vector<SchedGroup>>();
  }
}

void from_json(const json& value, ChoreographyTask& task) {
  if (!value.is_object()) {
    throw std::invalid_argument(
        "ChoreographyTask must be an object");
  }
  if (value.contains("name")) {
    value.at("name").get_to(task.name);
  }
  if (value.contains("processor")) {
    value.at("processor").get_to(task.processor);
  }
  if (value.contains("prio")) {
    value.at("prio").get_to(task.prio);
  }
}

void from_json(const json& value, ChoreographyConf& conf) {
  if (!value.is_object()) {
    throw std::invalid_argument(
        "ChoreographyConf must be an object");
  }
  if (value.contains("choreography_processor_num")) {
    value.at("choreography_processor_num")
        .get_to(conf.choreography_processor_num);
  }
  if (value.contains("choreography_affinity")) {
    value.at("choreography_affinity")
        .get_to(conf.choreography_affinity);
  }
  if (value.contains("choreography_processor_policy")) {
    value.at("choreography_processor_policy")
        .get_to(conf.choreography_processor_policy);
  }
  if (value.contains("choreography_processor_prio")) {
    value.at("choreography_processor_prio")
        .get_to(conf.choreography_processor_prio);
  }
  if (value.contains("choreography_cpuset")) {
    value.at("choreography_cpuset")
        .get_to(conf.choreography_cpuset);
  }
  if (value.contains("pool_processor_num")) {
    value.at("pool_processor_num")
        .get_to(conf.pool_processor_num);
  }
  if (value.contains("pool_affinity")) {
    value.at("pool_affinity").get_to(conf.pool_affinity);
  }
  if (value.contains("pool_processor_policy")) {
    value.at("pool_processor_policy")
        .get_to(conf.pool_processor_policy);
  }
  if (value.contains("pool_processor_prio")) {
    value.at("pool_processor_prio")
        .get_to(conf.pool_processor_prio);
  }
  if (value.contains("pool_cpuset")) {
    value.at("pool_cpuset").get_to(conf.pool_cpuset);
  }
  if (value.contains("tasks")) {
    conf.tasks = value.at("tasks")
                     .get<std::vector<ChoreographyTask>>();
  }
}

void from_json(const json& value, SchedulerConf& conf) {
  if (!value.is_object()) {
    throw std::invalid_argument("SchedulerConf must be an object");
  }
  if (value.contains("policy")) {
    value.at("policy").get_to(conf.policy);
  }
  if (value.contains("routine_num")) {
    value.at("routine_num").get_to(conf.routine_num);
  }
  if (value.contains("default_proc_num")) {
    value.at("default_proc_num").get_to(conf.default_proc_num);
  }
  if (value.contains("max_task_queue_size")) {
    value.at("max_task_queue_size")
        .get_to(conf.max_task_queue_size);
  }
  if (value.contains("process_level_cpuset")) {
    value.at("process_level_cpuset")
        .get_to(conf.process_level_cpuset);
  }
  if (value.contains("threads")) {
    conf.threads =
        value.at("threads").get<std::vector<InnerThread>>();
  }
  if (value.contains("classic_conf")) {
    conf.classic_conf =
        value.at("classic_conf").get<ClassicConf>();
  }
  if (value.contains("choreography_conf")) {
    conf.choreography_conf =
        value.at("choreography_conf").get<ChoreographyConf>();
  }
}

void from_json(const json& value, ShmMulticastLocator& locator) {
  if (!value.is_object()) {
    throw std::invalid_argument(
        "ShmMulticastLocator must be an object");
  }
  if (value.contains("ip")) {
    value.at("ip").get_to(locator.ip);
  }
  if (value.contains("port")) {
    value.at("port").get_to(locator.port);
  }
}

void from_json(const json& value, ShmConf& conf) {
  if (!value.is_object()) {
    throw std::invalid_argument("ShmConf must be an object");
  }
  if (value.contains("notifier_type")) {
    value.at("notifier_type").get_to(conf.notifier_type);
  }
  if (value.contains("shm_type")) {
    value.at("shm_type").get_to(conf.shm_type);
  }
  if (value.contains("shm_locator")) {
    conf.shm_locator =
        value.at("shm_locator").get<ShmMulticastLocator>();
  }
}

void from_json(const json& value, CommunicationMode& mode) {
  if (!value.is_object()) {
    throw std::invalid_argument(
        "CommunicationMode must be an object");
  }
  if (value.contains("same_proc")) {
    mode.same_proc = ParseModeValue(
        value.at("same_proc"), "same_proc");
  }
  if (value.contains("diff_proc")) {
    mode.diff_proc = ParseModeValue(
        value.at("diff_proc"), "diff_proc");
  }
  if (value.contains("diff_host")) {
    mode.diff_host = ParseModeValue(
        value.at("diff_host"), "diff_host");
  }
}

void from_json(const json& value, TransportConf& conf) {
  if (!value.is_object()) {
    throw std::invalid_argument("TransportConf must be an object");
  }
  if (value.contains("mode")) {
    conf.mode =
        ParseModeValue(value.at("mode"), "mode");
  }
  if (value.contains("shm_conf")) {
    conf.shm_conf = value.at("shm_conf").get<ShmConf>();
  }
  if (value.contains("communication_mode")) {
    conf.communication_mode =
        value.at("communication_mode").get<CommunicationMode>();
  }
}

void from_json(const json& value, CmwConfig& conf) {
  if (!value.is_object()) {
    throw std::invalid_argument("CmwConfig must be an object");
  }
  if (value.contains("scheduler_conf")) {
    conf.scheduler_conf =
        value.at("scheduler_conf").get<SchedulerConf>();
  }
  if (value.contains("transport_conf")) {
    conf.transport_conf =
        value.at("transport_conf").get<TransportConf>();
  }
}

bool GetCmwConfFromString(const std::string& content,
                          CmwConfig* config) {
  if (config == nullptr) {
    return false;
  }
  try {
    const json document = json::parse(content);
    CmwConfig parsed;
    document.get_to(parsed);
    *config = std::move(parsed);
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

bool GetCmwConfFromFile(const std::string& file_path,
                        CmwConfig* config) {
  if (config == nullptr || file_path.empty()) {
    return false;
  }
  std::ifstream input(file_path);
  if (!input.is_open()) {
    return false;
  }
  std::ostringstream buffer;
  buffer << input.rdbuf();
  return GetCmwConfFromString(buffer.str(), config);
}

}  // namespace config
}  // namespace cyber
