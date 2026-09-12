#pragma once

#ifndef CYBER_CONFIG_TOPOLOGY_CHANGE_H_
#define CYBER_CONFIG_TOPOLOGY_CHANGE_H_

#include <cstdint>

#include "config/role_attributes.h"

namespace cyber {
namespace config {

enum ChangeType {
  CHANGE_NODE = 1,
  CHANGE_CHANNEL = 2,
  CHANGE_SERVICE = 3,
  CHANGE_PARTICIPANT = 4,
};

enum OperateType {
  OPT_JOIN = 1,
  OPT_LEAVE = 2,
};

enum RoleType {
  ROLE_NODE = 1,
  ROLE_WRITER = 2,
  ROLE_READER = 3,
  ROLE_SERVER = 4,
  ROLE_CLIENT = 5,
  ROLE_PARTICIPANT = 6,
};

/**
 * @brief 拓扑成员加入或离开时发送的变更描述。
 */
struct ChangeMsg {
  std::uint64_t timestamp = 0;
  ChangeType change_type = CHANGE_NODE;
  OperateType operate_type = OPT_JOIN;
  RoleType role_type = ROLE_NODE;
  RoleAttributes role_attr;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_TOPOLOGY_CHANGE_H_
