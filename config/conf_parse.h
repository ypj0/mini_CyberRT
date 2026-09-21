#pragma once

#ifndef CYBER_CONFIG_CONF_PARSE_H_
#define CYBER_CONFIG_CONF_PARSE_H_

#include <string>

#include <nlohmann/json.hpp>

#include "config/cmw_conf.h"

namespace cyber {
namespace config {

void from_json(const nlohmann::json& json, InnerThread& thread);
void from_json(const nlohmann::json& json, ClassicTask& task);
void from_json(const nlohmann::json& json, SchedGroup& group);
void from_json(const nlohmann::json& json, ClassicConf& conf);
void from_json(const nlohmann::json& json,
               ChoreographyTask& task);
void from_json(const nlohmann::json& json,
               ChoreographyConf& conf);
void from_json(const nlohmann::json& json,
               SchedulerConf& conf);
void from_json(const nlohmann::json& json,
               ShmMulticastLocator& locator);
void from_json(const nlohmann::json& json, ShmConf& conf);
void from_json(const nlohmann::json& json,
               CommunicationMode& mode);
void from_json(const nlohmann::json& json,
               TransportConf& conf);
void from_json(const nlohmann::json& json, CmwConfig& conf);

bool GetCmwConfFromFile(const std::string& file_path,
                        CmwConfig* config);
bool GetCmwConfFromString(const std::string& content,
                          CmwConfig* config);

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_CONF_PARSE_H_
