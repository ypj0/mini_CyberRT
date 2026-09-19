#pragma once

#ifndef CYBER_CLASS_LOADER_REGISTER_MACRO_H_
#define CYBER_CLASS_LOADER_REGISTER_MACRO_H_

#include "class_loader/utility/class_loader_utility.h"

#define CYBER_CLASS_LOADER_REGISTER_CLASS_INTERNAL_IMPL(                  \
    Derived, Base, UniqueId)                                              \
  namespace {                                                             \
  struct CyberClassLoaderProxy##UniqueId {                                \
    CyberClassLoaderProxy##UniqueId() {                                   \
      ::cyber::class_loader::RegisterClass<Derived, Base>(#Derived);      \
    }                                                                     \
  };                                                                      \
  const CyberClassLoaderProxy##UniqueId                                    \
      cyber_class_loader_proxy_##UniqueId;                                \
  }

#define CYBER_CLASS_LOADER_REGISTER_CLASS_INTERNAL(                       \
    Derived, Base, UniqueId)                                              \
  CYBER_CLASS_LOADER_REGISTER_CLASS_INTERNAL_IMPL(                        \
      Derived, Base, UniqueId)

#define CYBER_CLASS_LOADER_REGISTER_CLASS(Derived, Base)                  \
  CYBER_CLASS_LOADER_REGISTER_CLASS_INTERNAL(                             \
      Derived, Base, __COUNTER__)

// 兼容 CMW 原有宏名。实现会使用 __COUNTER__ 生成每个翻译单元内唯一的代理。
#define CLASS_LOADER_REGISTER_CLASS(Derived, Base)                        \
  CYBER_CLASS_LOADER_REGISTER_CLASS(Derived, Base)

#endif  // CYBER_CLASS_LOADER_REGISTER_MACRO_H_
