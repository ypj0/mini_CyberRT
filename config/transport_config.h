#pragma once

#ifndef CYBER_CONFIG_TRANSPORT_CONFIG_H_
#define CYBER_CONFIG_TRANSPORT_CONFIG_H_

#include <cstdint>
#include <string>

namespace cyber {
namespace config {

/**
 * @brief CMW 对齐的传输模式枚举。
 *
 * 当前项目实现 IntraProcess、SHM 和 RTPS；HYBRID 仅保留模式定义。
 */
enum class OptionalMode {
  kRtps = 0,
  kShm = 1,
  kHybrid = 2,
  kIntraProcess = 3,
};

struct ShmMulticastLocator {
  std::string ip = "239.255.0.100";
  std::uint32_t port = 8888;
};

struct ShmConf {
  std::string notifier_type = "condition";
  std::string shm_type = "posix";
  ShmMulticastLocator shm_locator;
};

struct CommunicationMode {
  OptionalMode same_proc = OptionalMode::kIntraProcess;
  OptionalMode diff_proc = OptionalMode::kShm;
  OptionalMode diff_host = OptionalMode::kRtps;
};

struct TransportConf {
  OptionalMode mode = OptionalMode::kRtps;
  ShmConf shm_conf;
  CommunicationMode communication_mode;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_TRANSPORT_CONFIG_H_
