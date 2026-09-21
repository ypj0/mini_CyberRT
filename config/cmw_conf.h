#pragma once

#ifndef CYBER_CONFIG_CMW_CONF_H_
#define CYBER_CONFIG_CMW_CONF_H_

#include "config/scheduler_conf.h"
#include "config/transport_config.h"

namespace cyber {
namespace config {

/**
 * @brief 一份完整的 CMW 配置文件。
 *
 * 字段名保持 CMW 的 scheduler_conf/transport_conf 结构，便于直接读取原项目
 * 的 JSON 配置。项目支持的功能会在解析时转换成自己的强类型枚举。
 */
struct CmwConfig {
  SchedulerConf scheduler_conf;
  TransportConf transport_conf;
};

}  // namespace config
}  // namespace cyber

#endif  // CYBER_CONFIG_CMW_CONF_H_
