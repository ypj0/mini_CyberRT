#pragma once

#ifndef CYBER_COMMON_ENVIRONMENT_H_
#define CYBER_COMMON_ENVIRONMENT_H_

#include <cstdlib>
#include <string>

namespace cyber {
namespace common {

/**
 * @brief 读取环境变量；变量不存在或为空时返回调用者提供的默认值。
 */
inline std::string GetEnv(
    const std::string& name,
    const std::string& default_value = {}) {
  const char* value = std::getenv(name.c_str());
  if (value == nullptr || value[0] == '\0') {
    return default_value;
  }
  return value;
}

/**
 * @brief 返回 CMW 配置和资源文件的根目录。
 *
 * CMW_PATH 优先，CYBER_PATH 作为本项目兼容别名；两者都未设置时保持 CMW 的
 * `/cmw` 默认值。相对路径由调用者结合 GetAbsolutePath 使用。
 */
inline std::string WorkRoot() {
  const std::string cmw_path = GetEnv("CMW_PATH");
  if (!cmw_path.empty()) {
    return cmw_path;
  }
  const std::string cyber_path = GetEnv("CYBER_PATH");
  return cyber_path.empty() ? "/cmw" : cyber_path;
}

}  // namespace common
}  // namespace cyber

#endif  // CYBER_COMMON_ENVIRONMENT_H_
