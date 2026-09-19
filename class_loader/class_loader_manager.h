#pragma once

#ifndef CYBER_CLASS_LOADER_CLASS_LOADER_MANAGER_H_
#define CYBER_CLASS_LOADER_CLASS_LOADER_MANAGER_H_

#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "class_loader/class_loader.h"

namespace cyber {
namespace class_loader {

/**
 * @brief 管理多个动态库及其类加载器。
 *
 * 同一路径只创建一个 ClassLoader。CreateClassObj 可以在全部库中按类名查找，
 * 也可以指定库路径。返回值仍持有库生命周期，不要求调用者先管理裸指针。
 */
class ClassLoaderManager {
 public:
  ClassLoaderManager() = default;
  ~ClassLoaderManager();

  ClassLoaderManager(const ClassLoaderManager&) = delete;
  ClassLoaderManager& operator=(const ClassLoaderManager&) = delete;

  bool LoadLibrary(const std::string& library_path);
  void UnloadAllLibraries();
  bool IsLibraryValid(const std::string& library_path) const;

  template <typename Base>
  std::shared_ptr<Base> CreateClassObj(
      const std::string& class_name);

  template <typename Base>
  std::shared_ptr<Base> CreateClassObj(
      const std::string& class_name,
      const std::string& library_path);

  template <typename Base>
  bool IsClassValid(
      const std::string& class_name) const;

  template <typename Base>
  std::vector<std::string> GetValidClassNames() const;

 private:
  std::shared_ptr<ClassLoader> GetClassLoaderByLibPath(
      const std::string& library_path) const;
  std::vector<std::shared_ptr<ClassLoader>>
  GetAllValidClassLoaders() const;
  int UnloadLibrary(const std::string& library_path);

  mutable std::mutex mutex_;
  std::map<std::string, std::shared_ptr<ClassLoader>>
      libpath_loader_map_;
};

template <typename Base>
std::shared_ptr<Base> ClassLoaderManager::CreateClassObj(
    const std::string& class_name) {
  for (const auto& loader : GetAllValidClassLoaders()) {
    if (loader->IsClassValid<Base>(class_name)) {
      return loader->CreateClassObj<Base>(class_name);
    }
  }
  return nullptr;
}

template <typename Base>
std::shared_ptr<Base> ClassLoaderManager::CreateClassObj(
    const std::string& class_name,
    const std::string& library_path) {
  auto loader = GetClassLoaderByLibPath(library_path);
  return loader == nullptr
             ? nullptr
             : loader->CreateClassObj<Base>(class_name);
}

template <typename Base>
bool ClassLoaderManager::IsClassValid(
    const std::string& class_name) const {
  const auto names = GetValidClassNames<Base>();
  return std::find(names.begin(), names.end(), class_name) !=
         names.end();
}

template <typename Base>
std::vector<std::string> ClassLoaderManager::GetValidClassNames() const {
  std::vector<std::string> all_names;
  for (const auto& loader : GetAllValidClassLoaders()) {
    auto names = loader->GetValidClassNames<Base>();
    all_names.insert(
        all_names.end(), names.begin(), names.end());
  }
  std::sort(all_names.begin(), all_names.end());
  all_names.erase(
      std::unique(all_names.begin(), all_names.end()),
      all_names.end());
  return all_names;
}

}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_CLASS_LOADER_CLASS_LOADER_MANAGER_H_
