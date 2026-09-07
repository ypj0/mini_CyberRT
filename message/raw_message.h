#pragma once

#ifndef CYBER_MESSAGE_RAW_MESSAGE_H_
#define CYBER_MESSAGE_RAW_MESSAGE_H_

#include <cstdint>
#include <cstring>
#include <limits>
#include <string>

#include "message/protobuf_factory.h"

namespace cyber {
namespace message {

/**
 * @brief 已编码字节流的不透明消息包装。
 *
 * RawMessage 不解析底层内容，Protobuf 序列化结果或其他已完成编码的字节都可以
 * 放进来。Transport 对它使用同一套 SerializeToArray/ParseFromArray 接口，但不会
 * 再多做一层 Protobuf 编解码。
 *
 * 注意：message 字段才会进入线传输的 content；timestamp 是本进程中的伴随字段，
 * 不会由本类的 SerializeToArray 自动写入字节流。
 */
struct RawMessage {
  RawMessage() = default;
  explicit RawMessage(const std::string& data) : message(data) {}
  RawMessage(const std::string& data, std::uint64_t ts)
      : message(data), timestamp(ts) {}

  RawMessage(const RawMessage&) = default;
  RawMessage& operator=(const RawMessage&) = default;
  RawMessage(RawMessage&&) noexcept = default;
  RawMessage& operator=(RawMessage&&) noexcept = default;
  ~RawMessage() = default;

  class Descriptor {
   public:
    std::string full_name() const {
      return "apollo.cyber.message.RawMessage";
    }
    std::string name() const { return "apollo.cyber.message.RawMessage"; }
  };

  static const Descriptor* descriptor() {
    static const Descriptor descriptor;
    return &descriptor;
  }

  static void GetDescriptorString(const std::string& type,
                                  std::string* desc_str) {
    ProtobufFactory::Instance()->GetDescriptorString(type, desc_str);
  }

  bool SerializeToArray(void* data, int size) const {
    if (data == nullptr || size < 0 || ByteSize() < 0 ||
        size < ByteSize()) {
      return false;
    }

    if (!message.empty()) {
      std::memcpy(data, message.data(), message.size());
    }
    return true;
  }

  bool SerializeToString(std::string* str) const {
    if (str == nullptr) {
      return false;
    }
    *str = message;
    return true;
  }

  bool ParseFromArray(const void* data, int size) {
    if (data == nullptr || size <= 0) {
      return false;
    }
    message.assign(static_cast<const char*>(data),
                   static_cast<std::size_t>(size));
    return true;
  }

  bool ParseFromString(const std::string& str) {
    message = str;
    return true;
  }

  int ByteSize() const noexcept {
    if (message.size() >
        static_cast<std::size_t>(std::numeric_limits<int>::max())) {
      return -1;
    }
    return static_cast<int>(message.size());
  }

  static std::string TypeName() {
    return "apollo.cyber.message.RawMessage";
  }

  std::string message;
  std::uint64_t timestamp = 0;
};

}  // namespace message
}  // namespace cyber

#endif  // CYBER_MESSAGE_RAW_MESSAGE_H_
