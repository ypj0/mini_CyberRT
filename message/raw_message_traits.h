#pragma once

#ifndef CYBER_MESSAGE_RAW_MESSAGE_TRAITS_H_
#define CYBER_MESSAGE_RAW_MESSAGE_TRAITS_H_

#include "message/raw_message.h"

namespace cyber {
namespace message {

/**
 * RawMessage 使用 ByteSize()，而 Protobuf 生成类使用 ByteSizeLong()。
 * 保留这三个非模板重载后，原有调用 SerializeToArray(raw, ...)、
 * ByteSize(raw) 的代码无需修改，模板重载会通过普通重载决议自动让位。
 */
inline bool SerializeToArray(const RawMessage& message, void* data, int size) {
  return message.SerializeToArray(data, size);
}

inline bool ParseFromArray(const void* data, int size, RawMessage* message) {
  return message != nullptr && message->ParseFromArray(data, size);
}

inline int ByteSize(const RawMessage& message) { return message.ByteSize(); }

}  // namespace message
}  // namespace cyber

#endif  // CYBER_MESSAGE_RAW_MESSAGE_TRAITS_H_
