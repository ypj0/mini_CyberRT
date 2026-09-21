#include "common/global_data.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <unistd.h>

#include <climits>
#include <cstdlib>
#include <limits>
#include <new>
#include <string>
#include <utility>

#include "common/environment.h"
#include "common/file.h"
#include "config/conf_parse.h"

namespace cyber {
namespace common {
namespace {

std::atomic<GlobalData*> g_instance{nullptr};
std::once_flag g_instance_once;

std::uint64_t FindAvailableId(
    const std::uint64_t initial,
    const std::unordered_map<std::uint64_t, std::string>& reverse) {
  std::uint64_t id = initial;
  while (reverse.find(id) != reverse.end()) {
    ++id;
    if (id == 0) {
      id = 1;
    }
  }
  return id;
}

}  // namespace

GlobalData* GlobalData::Instance(const bool create_if_needed) {
  if (!create_if_needed) {
    return g_instance.load(std::memory_order_acquire);
  }

  std::call_once(g_instance_once, [] {
    auto* instance = new (std::nothrow) GlobalData();
    g_instance.store(instance, std::memory_order_release);
  });
  return g_instance.load(std::memory_order_acquire);
}

GlobalData::GlobalData() {
  InitHostInfo();
  process_id_ = static_cast<std::int32_t>(getpid());

  char executable[PATH_MAX]{};
  const ssize_t length =
      ::readlink("/proc/self/exe", executable,
                 sizeof(executable) - 1);
  const std::string program =
      length > 0
          ? GetFileName(
                std::string(executable,
                            static_cast<std::size_t>(length)))
          : std::string();
  process_group_ =
      (program.empty() ? "cmw_default" : program) + "_" +
      std::to_string(process_id_);
  InitConfig();
}

GlobalData::~GlobalData() = default;

bool GlobalData::LoadConfigFile(const std::string& file_path) {
  config::CmwConfig parsed;
  if (!config::GetCmwConfFromFile(file_path, &parsed)) {
    return false;
  }
  config_ = std::move(parsed);
  return true;
}

void GlobalData::InitConfig() {
  const std::string explicit_path =
      GetEnv("CYBER_CONFIG_PATH");
  if (!explicit_path.empty() &&
      LoadConfigFile(explicit_path)) {
    return;
  }

  const std::string root_path =
      GetAbsolutePath(WorkRoot(), "conf/cmw.pb.conf");
  if (PathExists(root_path) && LoadConfigFile(root_path)) {
    return;
  }

#ifdef CMW_PROJECT_ROOT
  const std::string project_path =
      GetAbsolutePath(CMW_PROJECT_ROOT, "conf/cmw.pb.conf");
  if (PathExists(project_path)) {
    (void)LoadConfigFile(project_path);
  }
#endif
}

void GlobalData::SetProcessGroup(const std::string& process_group) {
  process_group_ = process_group;
}

std::uint64_t GlobalData::GenerateHashId(const std::string& name) noexcept {
  // FNV-1a 64 位：算法固定，不依赖某个标准库的 std::hash 实现。
  constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
  constexpr std::uint64_t kPrime = 1099511628211ULL;
  std::uint64_t hash = kOffsetBasis;
  for (const unsigned char byte : name) {
    hash ^= byte;
    hash *= kPrime;
  }
  return hash == 0 ? 1 : hash;
}

std::uint64_t GlobalData::RegisterNode(const std::string& node_name) {
  GlobalData* data = Instance();
  if (data == nullptr) {
    return 0;
  }

  std::lock_guard<std::mutex> lock(data->registry_mutex_);
  auto existing = data->node_ids_.find(node_name);
  if (existing != data->node_ids_.end()) {
    return existing->second;
  }

  const std::uint64_t id =
      FindAvailableId(GenerateHashId(node_name), data->node_names_);
  data->node_ids_.emplace(node_name, id);
  data->node_names_.emplace(id, node_name);
  return id;
}

std::uint64_t GlobalData::RegisterChannel(const std::string& channel_name) {
  GlobalData* data = Instance();
  if (data == nullptr) {
    return 0;
  }

  std::lock_guard<std::mutex> lock(data->registry_mutex_);
  auto existing = data->channel_ids_.find(channel_name);
  if (existing != data->channel_ids_.end()) {
    return existing->second;
  }

  const std::uint64_t id =
      FindAvailableId(GenerateHashId(channel_name), data->channel_names_);
  data->channel_ids_.emplace(channel_name, id);
  data->channel_names_.emplace(id, channel_name);
  return id;
}

std::uint64_t GlobalData::RegisterTaskName(const std::string& task_name) {
  GlobalData* data = Instance();
  if (data == nullptr) {
    return 0;
  }

  std::lock_guard<std::mutex> lock(data->registry_mutex_);
  auto existing = data->task_ids_.find(task_name);
  if (existing != data->task_ids_.end()) {
    return existing->second;
  }

  const std::uint64_t id =
      FindAvailableId(GenerateHashId(task_name), data->task_names_);
  data->task_ids_.emplace(task_name, id);
  data->task_names_.emplace(id, task_name);
  return id;
}

std::string GlobalData::GetNodeById(const std::uint64_t id) {
  GlobalData* data = Instance();
  if (data == nullptr) {
    return {};
  }
  std::lock_guard<std::mutex> lock(data->registry_mutex_);
  auto it = data->node_names_.find(id);
  return it == data->node_names_.end() ? std::string() : it->second;
}

std::string GlobalData::GetChannelById(const std::uint64_t id) {
  GlobalData* data = Instance();
  if (data == nullptr) {
    return {};
  }
  std::lock_guard<std::mutex> lock(data->registry_mutex_);
  auto it = data->channel_names_.find(id);
  return it == data->channel_names_.end() ? std::string() : it->second;
}

std::string GlobalData::GetTaskNameById(const std::uint64_t id) {
  GlobalData* data = Instance();
  if (data == nullptr) {
    return {};
  }
  std::lock_guard<std::mutex> lock(data->registry_mutex_);
  auto it = data->task_names_.find(id);
  return it == data->task_names_.end() ? std::string() : it->second;
}

void GlobalData::InitHostInfo() {
  char host_name[1024]{};
  if (gethostname(host_name, sizeof(host_name) - 1) == 0) {
    host_name_ = host_name;
  }
  if (host_name_.empty()) {
    host_name_ = "localhost";
  }

  host_ip_ = "127.0.0.1";
  const char* ip_env = std::getenv("CYBER_IP");
  if (ip_env != nullptr && ip_env[0] != '\0') {
    host_ip_ = ip_env;
    return;
  }

  ifaddrs* addresses = nullptr;
  if (getifaddrs(&addresses) != 0) {
    return;
  }

  for (ifaddrs* item = addresses; item != nullptr; item = item->ifa_next) {
    if (item->ifa_addr == nullptr ||
        item->ifa_addr->sa_family != AF_INET) {
      continue;
    }

    char address[NI_MAXHOST]{};
    if (getnameinfo(item->ifa_addr, sizeof(sockaddr_in), address,
                    sizeof(address), nullptr, 0, NI_NUMERICHOST) != 0) {
      continue;
    }
    const std::string candidate(address);
    if (candidate.rfind("127.", 0) != 0) {
      host_ip_ = candidate;
      break;
    }
  }
  freeifaddrs(addresses);
}

}  // namespace common
}  // namespace cyber
