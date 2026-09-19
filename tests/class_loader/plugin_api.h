#pragma once

#ifndef CYBER_TESTS_CLASS_LOADER_PLUGIN_API_H_
#define CYBER_TESTS_CLASS_LOADER_PLUGIN_API_H_

#include <string>

namespace cyber {
namespace class_loader {
namespace test {

class PluginBase {
 public:
  virtual ~PluginBase() = default;
  virtual std::string Name() const = 0;
};

}  // namespace test
}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_TESTS_CLASS_LOADER_PLUGIN_API_H_
