#pragma once

#ifndef CYBER_COMMON_TYPES_H_
#define CYBER_COMMON_TYPES_H_

#include <cstdint>

namespace cyber {

/**
 * @brief DataVisitor 等多消息模板用来表示“没有这个类型参数”的占位类型。
 *
 * 例如 DataVisitor<MessageA, MessageB> 的默认模板参数是 NullType，表示当前
 * 访问者只接收两个 Channel，而不是四个。
 */
class NullType {};

enum ReturnCode {
  SUCC = 0,
  FAIL = 1,
};

/**
 * @brief 描述节点、Writer 和 Reader 之间所在的运行位置。
 */
enum Relation : std::uint8_t {
  NO_RELATION = 0,
  DIFF_HOST,
  DIFF_PROC,
  SAME_PROC,
};

inline constexpr char SRV_CHANNEL_REQ_SUFFIX[] = "__SRV__REQUEST";
inline constexpr char SRV_CHANNEL_RES_SUFFIX[] = "__SRV__RESPONSE";

}  // namespace cyber

#endif  // CYBER_COMMON_TYPES_H_
