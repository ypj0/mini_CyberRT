#pragma once

#ifndef CYBER_MESSAGE_PROTOBUF_TRAITS_H_
#define CYBER_MESSAGE_PROTOBUF_TRAITS_H_

#include <concepts>
#include <string>

#include "google/protobuf/message.h"

#include "message/protobuf_factory.h"

namespace cyber {
namespace message {

/**
 * @brief 判断 T 是否是完整的 google::protobuf::Message 派生类。
 *
 * protobuf::MessageLite 不支持 Descriptor，所以这里不能只检查 MessageLite。
 * std::derived_from 还会检查继承是否 public 且无歧义，比原版裸用
 * std::is_base_of 更精确。
 */
template <typename T>
concept ProtobufMessage = std::derived_from<T, google::protobuf::Message>;

template <typename MessageT>
  requires ProtobufMessage<MessageT>
inline std::string MessageType() {
  return MessageT::descriptor()->full_name();
}

template <typename MessageT>
  requires ProtobufMessage<MessageT>
std::string MessageType(const MessageT& message) {
  return message.GetDescriptor()->full_name();
}

template <typename MessageT>
  requires ProtobufMessage<MessageT>
inline void GetDescriptorString(const MessageT& message,
                                std::string* desc_str) {
  ProtobufFactory::GetDescriptorString(message, desc_str);
}

template <typename MessageT>
  requires ProtobufMessage<MessageT>
inline void GetDescriptorString(const std::string& type,
                                std::string* desc_str) {
  ProtobufFactory::Instance()->GetDescriptorString(type, desc_str);
}

template <typename MessageT>
  requires ProtobufMessage<MessageT>
bool RegisterMessage(const MessageT& message) {
  return ProtobufFactory::Instance()->RegisterMessage(message);
}

}  // namespace message
}  // namespace cyber

#endif  // CYBER_MESSAGE_PROTOBUF_TRAITS_H_
