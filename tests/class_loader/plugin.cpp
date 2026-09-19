#include "tests/class_loader/plugin_api.h"

#include <string>

#include "class_loader/class_loader_register_macro.h"

namespace {

class Circle final
    : public cyber::class_loader::test::PluginBase {
 public:
  std::string Name() const override { return "Circle"; }
};

class Rectangle final
    : public cyber::class_loader::test::PluginBase {
 public:
  std::string Name() const override { return "Rectangle"; }
};

}  // namespace

CLASS_LOADER_REGISTER_CLASS(Circle, cyber::class_loader::test::PluginBase);
CLASS_LOADER_REGISTER_CLASS(
    Rectangle, cyber::class_loader::test::PluginBase);
