#pragma once

#ifndef CYBER_CLASS_LOADER_UTILITY_CLASS_FACTORY_H_
#define CYBER_CLASS_LOADER_UTILITY_CLASS_FACTORY_H_

#include "class_loader/utility/class_loader_utility.h"

namespace cyber {
namespace class_loader {
namespace utility {

/**
 * CMW 把类工厂的具体类型放在此头文件中。当前实现通过 RegisterClass 和
 * CreateObject 暴露相同的注册、创建能力，不需要调用方直接持有裸工厂对象；
 * 保留这个头文件用于源文件包含兼容。
 */

}  // namespace utility
}  // namespace class_loader
}  // namespace cyber

#endif  // CYBER_CLASS_LOADER_UTILITY_CLASS_FACTORY_H_
