#pragma once

#ifndef CYBER_CLASS_LOADER_UTILITY_CLASS_LOADER_UTILITY_H_
#define CYBER_CLASS_LOADER_UTILITY_CLASS_LOADER_UTILITY_H_

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <vector>

#include "class_loader/shared_library/shared_library.h"

namespace cyber {
namespace class_loader {

namespace utility {

/**
 * @brief 维护已经加载的动态库和动态库注册的类工厂。
 *
 * 一次 dlopen 对应一个 LoadedLibrary。所有 ClassLoader 对象以及对库内对象
 * 的所有权都会共享这个 LoadedLibrary；最后一个持有者消失前不会执行 dlclose。
 */
class LoadedLibrary {
 public:
  LoadedLibrary(std::string path, std::uint64_t token);
  ~LoadedLibrary();

  LoadedLibrary(const LoadedLibrary&) = delete;
  LoadedLibrary& operator=(const LoadedLibrary&) = delete;

  void Load();
  bool IsLoaded() const;

  const std::string& path() const noexcept { return path_; }
  std::uint64_t token() const noexcept { return token_; }
  const SharedLibrary& shared_library() const noexcept {
    return library_;
  }

 private:
  std::string path_;
  std::uint64_t token_ = 0;
  SharedLibrary library_;
};

using LoadedLibraryPtr = std::shared_ptr<LoadedLibrary>;

std::string NormalizeLibraryPath(const std::string& path);
LoadedLibraryPtr GetOrLoadLibrary(const std::string& path);
bool IsLibraryLoaded(const std::string& path);

void RegisterFactory(const std::string& class_name,
                     const std::string& base_class_name,
                     void* (*create_object)());
std::vector<std::string> GetValidClassNames(
    const std::string& base_class_name,
    std::uint64_t library_token);
void* CreateObject(const std::string& class_name,
                   const std::string& base_class_name,
                   std::uint64_t library_token);

std::uint64_t CurrentLoadingLibraryToken() noexcept;
void SetCurrentLoadingLibraryToken(std::uint64_t token) noexcept;
void UnregisterFactory(std::uint64_t library_token);

}  // namespace utility

/**
 * @brief 把 Derived 注册到 Base 的类型工厂表中。
 *
 * 宏会在动态库加载期间调用此函数。工厂只保存不含插件析构逻辑的普通记录；
 * 卸载库前注册表先删除这些记录，再由 LoadedLibrary 执行 dlclose。
 */
template <typename Derived, typename Base>
void RegisterClass(const std::string& class_name,
                   const std::string& = {}) {
  static_assert(std::is_base_of_v<Base, Derived>,
                "Derived must inherit from Base");
  static_assert(std::has_virtual_destructor_v<Base>,
                "Base must have a virtual destructor");

  utility::RegisterFactory(
      class_name, typeid(Base).name(),
      []() -> void* {
        // 先完成 Derived* 到 Base* 的静态转换，再把 Base 子对象地址交给
        // 类型擦除接口。多重继承时这能保留正确的 Base 指针调整。
        return static_cast<Base*>(new Derived());
      });
}

}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_CLASS_LOADER_UTILITY_CLASS_LOADER_UTILITY_H_
