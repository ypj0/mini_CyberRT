#pragma once

#ifndef CYBER_CONFIG_TRANSPORT_CONFIG_H_
#define CYBER_CONFIG_TRANSPORT_CONFIG_H_

namespace cyber {
namespace config {

/**
 * @brief CMW 对齐的传输模式枚举。
 *
 * 当前项目实现 IntraProcess；RTPS/SHM 接口位置保留，供后续接入真实后端。
 */
enum class OptionalMode {
  kRtps = 0,
  kShm = 1,
  kHybrid = 2,
  kIntraProcess = 3,
};

struct TransportConf {
  OptionalMode mode = OptionalMode::kIntraProcess;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_TRANSPORT_CONFIG_H_
