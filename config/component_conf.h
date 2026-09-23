#pragma once

#ifndef CYBER_CONFIG_COMPONENT_CONF_H_
#define CYBER_CONFIG_COMPONENT_CONF_H_

#include <cstdint>
#include <string>
#include <vector>

#include "config/qos_profile.h"

namespace cyber {
namespace config {

struct ReaderConfig {
  std::string channel_name;
  QosProfile qos_profile;
  std::uint32_t pending_queue_size = 1;
};

struct ComponentConfig {
  std::string name;
  std::string config_file_path;
  std::string flag_file_path;
  std::vector<ReaderConfig> readers;
};

struct TimerComponentConfig {
  std::string name;
  std::string config_file_path;
  std::string flag_file_path;
  std::uint32_t interval = 0;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_COMPONENT_CONF_H_
