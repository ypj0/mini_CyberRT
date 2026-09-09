#pragma once

#ifndef CYBER_CONFIG_QOS_PROFILE_H_
#define CYBER_CONFIG_QOS_PROFILE_H_

#include <cstdint>

namespace cyber {
namespace config {

enum class QosHistoryPolicy : std::uint8_t {
  kSystemDefault = 0,
  kKeepLast = 1,
  kKeepAll = 2,
};

enum class QosReliabilityPolicy : std::uint8_t {
  kSystemDefault = 0,
  kReliable = 1,
  kBestEffort = 2,
};

enum class QosDurabilityPolicy : std::uint8_t {
  kSystemDefault = 0,
  kTransientLocal = 1,
  kVolatile = 2,
};

/**
 * @brief CMW Publisher/Subscriber 使用的轻量 QoS 描述。
 *
 * 这些字段只描述消息保存和传输期望，不依赖 Fast DDS 类型。后续传输后端可把
 * 它们映射为 DDS QoS 或共享内存配置。
 */
struct QosProfile {
  QosHistoryPolicy history = QosHistoryPolicy::kKeepLast;
  std::uint32_t depth = 2;
  std::uint32_t mps = 3;
  std::uint32_t msg_size = 0;
  QosReliabilityPolicy reliability = QosReliabilityPolicy::kReliable;
  QosDurabilityPolicy durability = QosDurabilityPolicy::kVolatile;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_QOS_PROFILE_H_
