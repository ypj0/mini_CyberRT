#pragma once

#ifndef CYBER_CLASS_LOADER_CLASS_LOADER_H_
#define CYBER_CLASS_LOADER_CLASS_LOADER_H_

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <typeinfo>
#include <vector>

#include "class_loader/class_loader_register_macro.h"
#include "class_loader/utility/class_loader_utility.h"

namespace cyber {
namespace class_loader {

/**
 * @brief 单个动态库的类加载入口。
 *
 * LoadLibrary/UnloadLibrary 保留 CMW 的引用计数语义；CreateClassObj 返回的
 * shared_ptr 额外持有 LoadedLibrary，所以即使先调用 UnloadLibrary，已经创建
 * 的对象仍可安全析构，直到最后一个对象销毁后才真正 dlclose。
 */
class ClassLoader {
 public:
  explicit ClassLoader(const std::string& library_path);
  ~ClassLoader();

  ClassLoader(const ClassLoader&) = delete;
  ClassLoader& operator=(const ClassLoader&) = delete;

  bool LoadLibrary();
  int UnloadLibrary();
  bool IsLibraryLoaded() const;

  const std::string& GetLibraryPath() const noexcept {
    return library_path_;
  }

  template <typename Base>
  std::vector<std::string> GetValidClassNames() const;

  template <typename Base>
  std::shared_ptr<Base> CreateClassObj(
      const std::string& class_name);

  template <typename Base>
  bool IsClassValid(const std::string& class_name) const;

 private:
  utility::LoadedLibraryPtr EnsureLibraryLoaded();

  std::string library_path_;
  mutable std::mutex mutex_;
  int loadlib_ref_count_ = 0;
  utility::LoadedLibraryPtr library_;
};

template <typename Base>
std::vector<std::string> ClassLoader::GetValidClassNames() const {
  utility::LoadedLibraryPtr library;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    library = library_;
  }
  if (library == nullptr) {
    return {};
  }
  return utility::GetValidClassNames(
      typeid(Base).name(), library->token());
}

template <typename Base>
bool ClassLoader::IsClassValid(
    const std::string& class_name) const {
  const auto names = GetValidClassNames<Base>();
  return std::find(names.begin(), names.end(), class_name) !=
         names.end();
}

template <typename Base>
std::shared_ptr<Base> ClassLoader::CreateClassObj(
    const std::string& class_name) {
  utility::LoadedLibraryPtr library = EnsureLibraryLoaded();
  if (library == nullptr) {
    return nullptr;
  }

  void* raw = utility::CreateObject(
      class_name, typeid(Base).name(), library->token());
  if (raw == nullptr) {
    return nullptr;
  }

  // raw 已经由 RegisterClass 转换为 Base*。deleter 持有 LoadedLibrary：
  // 先执行 delete，再在 lambda 析构时释放库引用，从而保证虚析构函数所在
  // 动态库在对象销毁过程中仍然映射。
  return std::shared_ptr<Base>(
      static_cast<Base*>(raw),
      [library = std::move(library)](Base* object) {
        delete object;
      });
}

}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_CLASS_LOADER_CLASS_LOADER_H_
