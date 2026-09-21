#pragma once

#ifndef CYBER_COMMON_FILE_H_
#define CYBER_COMMON_FILE_H_

#include <string>

namespace cyber {
namespace common {

/**
 * @brief 拼接目录前缀和相对路径，不解析其中的 `..`。
 *
 * 相对路径自身是绝对路径时直接返回；prefix 为空时也直接返回 relative_path。
 */
std::string GetAbsolutePath(const std::string& prefix,
                            const std::string& relative_path);

bool PathExists(const std::string& path);

std::string GetFileName(const std::string& path,
                        bool remove_extension = false);

}  // namespace common
}  // namespace cyber

#endif  // CYBER_COMMON_FILE_H_
