#include "class_loader/class_loader_manager.h"

#include <algorithm>
#include <utility>

namespace cyber {
namespace class_loader {

ClassLoaderManager::~ClassLoaderManager() {
  UnloadAllLibraries();
}

bool ClassLoaderManager::LoadLibrary(
    const std::string& library_path) {
  const std::string normalized =
      utility::NormalizeLibraryPath(library_path);
  std::lock_guard<std::mutex> lock(mutex_);
  auto existing = libpath_loader_map_.find(normalized);
  if (existing != libpath_loader_map_.end() &&
      existing->second != nullptr &&
      existing->second->IsLibraryLoaded()) {
    return true;
  }

  auto loader = std::make_shared<ClassLoader>(normalized);
  if (!loader->IsLibraryLoaded()) {
    return false;
  }
  libpath_loader_map_[normalized] = std::move(loader);
  return true;
}

bool ClassLoaderManager::IsLibraryValid(
    const std::string& library_path) const {
  return GetClassLoaderByLibPath(library_path) != nullptr;
}

std::shared_ptr<ClassLoader>
ClassLoaderManager::GetClassLoaderByLibPath(
    const std::string& library_path) const {
  const std::string normalized =
      utility::NormalizeLibraryPath(library_path);
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = libpath_loader_map_.find(normalized);
  if (it == libpath_loader_map_.end() || it->second == nullptr ||
      !it->second->IsLibraryLoaded()) {
    return nullptr;
  }
  return it->second;
}

std::vector<std::shared_ptr<ClassLoader>>
ClassLoaderManager::GetAllValidClassLoaders() const {
  std::vector<std::shared_ptr<ClassLoader>> result;
  std::lock_guard<std::mutex> lock(mutex_);
  for (const auto& [path, loader] : libpath_loader_map_) {
    (void)path;
    if (loader != nullptr && loader->IsLibraryLoaded()) {
      result.emplace_back(loader);
    }
  }
  return result;
}

int ClassLoaderManager::UnloadLibrary(
    const std::string& library_path) {
  const std::string normalized =
      utility::NormalizeLibraryPath(library_path);
  std::shared_ptr<ClassLoader> loader;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = libpath_loader_map_.find(normalized);
    if (it == libpath_loader_map_.end()) {
      return 0;
    }
    loader = std::move(it->second);
    libpath_loader_map_.erase(it);
  }
  return loader == nullptr ? 0 : loader->UnloadLibrary();
}

void ClassLoaderManager::UnloadAllLibraries() {
  std::vector<std::string> paths;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    paths.reserve(libpath_loader_map_.size());
    for (const auto& [path, loader] : libpath_loader_map_) {
      (void)loader;
      paths.emplace_back(path);
    }
  }
  for (const auto& path : paths) {
    (void)UnloadLibrary(path);
  }
}

}  // namespace class_loader
}  // namespace cyber
