#pragma once

#ifndef CYBER_CONFIG_ROLE_ATTRIBUTES_H_
#define CYBER_CONFIG_ROLE_ATTRIBUTES_H_

#include <cstdint>
#include <string>

#include "config/qos_profile.h"

namespace cyber {
namespace config {

/**
 * @brief CMW 拓扑中的 Node、Publisher、Subscriber 公共身份描述。
 *
 * channel_id、node_id 和 endpoint id 都由 GlobalData 按名称生成，因此同一个
 * 名称在同一进程内总对应相同的标识。
 */
struct RoleAttributes {
  std::string host_name;
  std::string host_ip;
  std::int32_t process_id = 0;

  std::string channel_name;
  std::uint64_t channel_id = 0;

  QosProfile qos_profile;
  std::uint64_t id = 0;

  std::string node_name;
  std::uint64_t node_id = 0;
  std::string message_type;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_ROLE_ATTRIBUTES_H_
