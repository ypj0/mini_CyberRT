#include "class_loader/class_loader.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "class_loader/class_loader_manager.h"
#include "class_loader/shared_library/shared_library.h"
#include "tests/class_loader/plugin_api.h"

namespace cyber {
namespace class_loader {
namespace {

using PluginBase = test::PluginBase;

constexpr const char* kPluginPath =
    CYBER_CLASS_LOADER_TEST_PLUGIN_PATH;

TEST(ClassLoaderTest, SharedLibraryLoadsSymbolsAndReportsMissingPaths) {
  SharedLibrary library;
  EXPECT_NO_THROW(library.Load(kPluginPath));
  EXPECT_TRUE(library.IsLoaded());
  EXPECT_FALSE(library.GetPath().empty());
  EXPECT_FALSE(library.HasSymbol("symbol_that_does_not_exist"));
  EXPECT_THROW(
      library.GetSymbol("symbol_that_does_not_exist"),
      SymbolNotFoundException);
  library.Unload();
  EXPECT_FALSE(library.IsLoaded());

  SharedLibrary invalid;
  EXPECT_THROW(
      invalid.Load("/definitely/not/a/shared/library.so"),
      LibraryLoadException);
}

TEST(ClassLoaderTest, LoadsCreatesAndListsRegisteredClasses) {
  ClassLoader loader(kPluginPath);
  ASSERT_TRUE(loader.IsLibraryLoaded());
  EXPECT_EQ(loader.GetLibraryPath(), kPluginPath);

  const auto names = loader.GetValidClassNames<PluginBase>();
  EXPECT_EQ(
      names, (std::vector<std::string>{"Circle", "Rectangle"}));
  EXPECT_TRUE(loader.IsClassValid<PluginBase>("Circle"));
  EXPECT_FALSE(loader.IsClassValid<PluginBase>("Unknown"));

  auto circle = loader.CreateClassObj<PluginBase>("Circle");
  ASSERT_NE(circle, nullptr);
  EXPECT_EQ(circle->Name(), "Circle");
  EXPECT_EQ(loader.CreateClassObj<PluginBase>("Unknown"), nullptr);

  // UnloadLibrary 只解除 ClassLoader 自己的引用。已有对象仍持有动态库，
  // 因此对象调用和销毁都必须继续保持代码映射。
  EXPECT_EQ(loader.UnloadLibrary(), 0);
  EXPECT_FALSE(loader.IsLibraryLoaded());
  EXPECT_EQ(circle->Name(), "Circle");
  circle.reset();
}

TEST(ClassLoaderTest, ManagerFindsClassesAcrossItsLoadedLibraries) {
  ClassLoaderManager manager;
  ASSERT_TRUE(manager.LoadLibrary(kPluginPath));
  EXPECT_TRUE(manager.IsLibraryValid(kPluginPath));
  EXPECT_TRUE(manager.IsClassValid<PluginBase>("Rectangle"));

  auto by_name = manager.CreateClassObj<PluginBase>("Rectangle");
  ASSERT_NE(by_name, nullptr);
  EXPECT_EQ(by_name->Name(), "Rectangle");

  auto by_library =
      manager.CreateClassObj<PluginBase>("Circle", kPluginPath);
  ASSERT_NE(by_library, nullptr);
  EXPECT_EQ(by_library->Name(), "Circle");
  EXPECT_EQ(
      manager.CreateClassObj<PluginBase>("Unknown"), nullptr);

  EXPECT_TRUE(manager.LoadLibrary(kPluginPath));
  manager.UnloadAllLibraries();
  EXPECT_FALSE(manager.IsLibraryValid(kPluginPath));

  // 管理器卸载后，已经创建的对象仍由共享库状态保活。
  EXPECT_EQ(by_name->Name(), "Rectangle");
  EXPECT_EQ(by_library->Name(), "Circle");
  by_name.reset();
  by_library.reset();
}

}  // namespace
}  // namespace class_loader
}  // namespace cyber
