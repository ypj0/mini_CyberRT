#pragma once

#ifndef CYBER_CLASS_LOADER_SHARED_LIBRARY_SHARED_LIBRARY_H_
#define CYBER_CLASS_LOADER_SHARED_LIBRARY_SHARED_LIBRARY_H_

#include <mutex>
#include <string>

#include "class_loader/shared_library/exceptions.h"

namespace cyber {
namespace class_loader {

/**
 * @brief 管理一个 dlopen 句柄的 RAII 封装。
 *
 * Load 会明确使用 RTLD_LAZY，并由 SHLIB_GLOBAL/SHLIB_LOCAL 控制符号可见性。
 * Unload 和析构都会释放句柄，重复 Unload 是安全的。
 */
class SharedLibrary {
 public:
  enum Flags {
    SHLIB_GLOBAL = 1,
    SHLIB_LOCAL = 2,
  };

  SharedLibrary() = default;
  explicit SharedLibrary(const std::string& path);
  SharedLibrary(const std::string& path, int flags);
  ~SharedLibrary();

  SharedLibrary(const SharedLibrary&) = delete;
  SharedLibrary& operator=(const SharedLibrary&) = delete;

  void Load(const std::string& path);
  void Load(const std::string& path, int flags);
  void Unload();

  bool IsLoaded() const;
  bool HasSymbol(const std::string& name) const;
  void* GetSymbol(const std::string& name) const;

  const std::string& GetPath() const noexcept { return path_; }

 private:
  mutable std::mutex mutex_;
  void* handle_ = nullptr;
  std::string path_;
  int flags_ = SHLIB_GLOBAL;
};

}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_CLASS_LOADER_SHARED_LIBRARY_SHARED_LIBRARY_H_
