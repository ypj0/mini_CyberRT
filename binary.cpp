#include "binary.h"

#include <mutex>
#include <string>

namespace cyber {
namespace binary {
namespace {

std::mutex mutex;
std::string binary_name;

}  // namespace

std::string GetName() {
  std::lock_guard<std::mutex> lock(mutex);
  return binary_name;
}

void SetName(const std::string& name) {
  std::lock_guard<std::mutex> lock(mutex);
  binary_name = name;
}

}  // namespace binary
}  // namespace cyber
