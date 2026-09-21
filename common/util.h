#pragma once

#ifndef CYBER_COMMON_UTIL_H_
#define CYBER_COMMON_UTIL_H_

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace cyber {
namespace common {

/**
 * @brief 使用固定 FNV-1a 算法生成字符串哈希。
 *
 * 与 GlobalData 使用同一算法，保证 Channel、Node 和相关资源名称在开发、
 * 测试和不同标准库实现中得到相同标识。
 */
inline std::uint64_t Hash(const std::string_view key) noexcept {
  constexpr std::uint64_t kOffsetBasis =
      14695981039346656037ULL;
  constexpr std::uint64_t kPrime = 1099511628211ULL;
  std::uint64_t hash = kOffsetBasis;
  for (const unsigned char byte : key) {
    hash ^= byte;
    hash *= kPrime;
  }
  return hash == 0 ? 1 : hash;
}

/**
 * @brief 解析十进制整数，失败时返回默认值。
 *
 * 数值溢出、空串和尾随非数字字符都属于解析失败，不会悄悄截断。
 */
template <typename Integer>
Integer ToInt(const std::string_view text,
              const Integer default_value = 0) noexcept {
  static_assert(std::is_integral_v<Integer>,
                "ToInt requires an integral type");
  Integer value{};
  const char* const begin = text.data();
  const char* const end = begin + text.size();
  const auto result =
      std::from_chars(begin, end, value);
  return result.ec == std::errc() && result.ptr == end
             ? value
             : default_value;
}

}  // namespace common
}  // namespace cyber

#endif  // CYBER_COMMON_UTIL_H_
