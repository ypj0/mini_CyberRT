#include "common/file.h"

#include <sys/stat.h>

#include <cstddef>
#include <string>

namespace cyber {
namespace common {

std::string GetAbsolutePath(const std::string& prefix,
                            const std::string& relative_path) {
  if (relative_path.empty()) {
    return prefix;
  }
  if (prefix.empty() || relative_path.front() == '/') {
    return relative_path;
  }
  if (prefix.back() == '/') {
    return prefix + relative_path;
  }
  return prefix + "/" + relative_path;
}

bool PathExists(const std::string& path) {
  if (path.empty()) {
    return false;
  }
  struct stat status {};
  return ::stat(path.c_str(), &status) == 0;
}

std::string GetFileName(const std::string& path,
                        const bool remove_extension) {
  const std::size_t slash = path.find_last_of('/');
  const std::size_t begin =
      slash == std::string::npos ? 0U : slash + 1U;
  std::size_t end = path.size();
  if (remove_extension) {
    const std::size_t dot = path.find_last_of('.');
    // dot == begin 表示 ".profile" 这类隐藏文件名，不把整个名字当成扩展名。
    if (dot != std::string::npos && dot > begin) {
      end = dot;
    }
  }
  return begin <= end && begin <= path.size()
             ? path.substr(begin, end - begin)
             : std::string();
}

}  // namespace common
}  // namespace cyber
