#pragma once

#ifndef CYBER_MESSAGE_MESSAGE_TRAITS_H_
#define CYBER_MESSAGE_MESSAGE_TRAITS_H_

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <type_traits>
#include <typeinfo>
#include <utility>

#include "message/message_header.h"
#include "message/protobuf_traits.h"
#include "message/raw_message_traits.h"

namespace cyber {
namespace message {

/*
 * 下面是一组 C++20 concept。CyberRT 原版先用 DEFINE_TYPE_TRAIT 找成员，再用
 * enable_if 重载。那种写法只能判断“名字是否存在”，不能准确表达参数和返回值；
 * concept 会检查完整表达式是否确实可调用。
 *
 * 为兼容已有代码，文件后半段仍保留 HasByteSize<T>::value 等旧 trait 名称。
 * 新代码可以直接写 static_assert(SerializableMessage<T>)，不需要访问 ::value。
 */

template <typename T>
concept ByteSizable = requires(const T& message) {
  { message.ByteSizeLong() } -> std::integral;
};

template <typename T>
concept TypeNameMember = requires(const T& message) {
  { message.TypeName() } -> std::convertible_to<std::string>;
};

template <typename T>
concept TypeNameStatic = requires {
  { T::TypeName() } -> std::convertible_to<std::string>;
};

template <typename T>
concept SetTypeNameMember = requires(T& message, const std::string& type) {
  message.SetTypeName(type);
};

template <typename T>
concept DescriptorStringProvider =
    requires(const std::string& type, std::string* output) {
      T::GetDescriptorString(type, output);
    };

template <typename T>
concept DescriptorProvider = requires {
  T::descriptor();
};

template <typename T>
concept MemberDescriptorProvider = requires(const T& message) {
  message.descriptor();
};

template <typename T>
concept FullNameProvider = requires(const T& descriptor) {
  { descriptor.full_name() } -> std::convertible_to<std::string>;
};

template <typename T>
concept SerializeToStringMember =
    requires(const T& message, std::string* output) {
      { message.SerializeToString(output) } -> std::convertible_to<bool>;
    };

template <typename T>
concept ParseFromStringMember =
    requires(T& message, const std::string& input) {
      { message.ParseFromString(input) } -> std::convertible_to<bool>;
    };

template <typename T>
concept SerializeToArrayMember =
    requires(const T& message, void* data, int size) {
      { message.SerializeToArray(data, size) } -> std::convertible_to<bool>;
    };

template <typename T>
concept ParseFromArrayMember =
    requires(T& message, const void* data, int size) {
      { message.ParseFromArray(data, size) } -> std::convertible_to<bool>;
    };

template <typename T>
concept SerializableMessage =
    SerializeToStringMember<T> && ParseFromStringMember<T> &&
    SerializeToArrayMember<T> && ParseFromArrayMember<T>;

// 以下结构体保持 CyberRT 原版的模板 trait 接口。内部直接复用 concept，因此
// 调用者仍可以写 HasSerializer<T>::value，但约束本身只在 concept 中维护一份。
template <typename T>
struct HasByteSize : std::bool_constant<ByteSizable<T>> {};

template <typename T>
struct HasType : std::bool_constant<TypeNameMember<T> || TypeNameStatic<T>> {};

template <typename T>
struct HasSetType : std::bool_constant<SetTypeNameMember<T>> {};

template <typename T>
struct HasGetDescriptorString : std::bool_constant<DescriptorStringProvider<T>> {
};

template <typename T>
struct HasDescriptor
    : std::bool_constant<DescriptorProvider<T> ||
                         MemberDescriptorProvider<T>> {};

template <typename T>
struct HasFullName : std::bool_constant<FullNameProvider<T>> {};

template <typename T>
struct HasSerializeToString : std::bool_constant<SerializeToStringMember<T>> {};

template <typename T>
struct HasParseFromString : std::bool_constant<ParseFromStringMember<T>> {};

template <typename T>
struct HasSerializeToArray : std::bool_constant<SerializeToArrayMember<T>> {};

template <typename T>
struct HasParseFromArray : std::bool_constant<ParseFromArrayMember<T>> {};

template <typename T>
struct HasSerializer : std::bool_constant<SerializableMessage<T>> {};

/**
 * @brief 取得一条消息在拓扑和传输层使用的类型名。
 *
 * 优先级与原版一致：
 * 1. Protobuf 生成类：Descriptor 的完整类型名；
 * 2. 定义了成员 TypeName()：调用实例方法；
 * 3. 定义了静态 TypeName()：调用静态方法（RawMessage 属于这一类）；
 * 4. 其他普通 C++ 类型：退化为 typeid(T).name()。
 */
template <typename T>
  requires TypeNameMember<T>
std::string MessageType(const T& message) {
  return message.TypeName();
}

template <typename T>
  requires(!TypeNameMember<T> && TypeNameStatic<T> && !ProtobufMessage<T>)
std::string MessageType(const T& message) {
  (void)message;
  return T::TypeName();
}

template <typename T>
  requires(!TypeNameMember<T> && !TypeNameStatic<T> && !ProtobufMessage<T>)
std::string MessageType(const T& message) {
  (void)message;
  return typeid(T).name();
}

template <typename T>
  requires(TypeNameStatic<T> && !ProtobufMessage<T>)
std::string MessageType() {
  return T::TypeName();
}

template <typename T>
  requires(!TypeNameStatic<T> && !ProtobufMessage<T>)
std::string MessageType() {
  return typeid(T).name();
}

template <typename T>
  requires SetTypeNameMember<T>
void SetTypeName(const std::string& type_name, T* message) {
  if (message != nullptr) {
    message->SetTypeName(type_name);
  }
}

template <typename T>
  requires(!SetTypeNameMember<T>)
void SetTypeName(const std::string& type_name, T* message) {
  (void)type_name;
  (void)message;
}

template <typename T>
  requires ByteSizable<T>
int ByteSize(const T& message) {
  const auto byte_size = message.ByteSizeLong();
  if (!std::in_range<int>(byte_size)) {
    return -1;
  }
  return static_cast<int>(byte_size);
}

template <typename T>
  requires(!ByteSizable<T>)
int ByteSize(const T& message) {
  (void)message;
  return -1;
}

/**
 * @brief 返回消息头与序列化正文的总字节数。
 *
 * 不支持 ByteSize 的类型返回 -1，调用者不应把它当作一块缓冲区大小去分配。
 */
template <typename T>
int FullByteSize(const T& message) {
  const int content_size = ByteSize(message);
  constexpr auto header_size = static_cast<int>(sizeof(MessageHeader));
  if (content_size < 0 ||
      content_size > std::numeric_limits<int>::max() - header_size) {
    return -1;
  }
  return content_size + header_size;
}

template <typename T>
  requires ParseFromArrayMember<T>
bool ParseFromArray(const void* data, int size, T* message) {
  if (data == nullptr || message == nullptr) {
    return false;
  }
  return message->ParseFromArray(data, size);
}

template <typename T>
  requires(!ParseFromArrayMember<T>)
bool ParseFromArray(const void* data, int size, T* message) {
  (void)data;
  (void)size;
  (void)message;
  return false;
}

template <typename T>
  requires ParseFromStringMember<T>
bool ParseFromString(const std::string& str, T* message) {
  return message != nullptr && message->ParseFromString(str);
}

template <typename T>
  requires(!ParseFromStringMember<T>)
bool ParseFromString(const std::string& str, T* message) {
  (void)str;
  (void)message;
  return false;
}

/**
 * @brief 解析 HC 格式：[MessageHeader][序列化正文]。
 *
 * 原版直接把缓冲区 reinterpret_cast 成 MessageHeader，遇到未按结构体对齐分配
 * 的网络缓冲区会产生未对齐访问。这里先 memcpy 到本地 MessageHeader，再检查
 * magic、消息头长度和正文长度，全部通过后才调用 ParseFromArray。
 */
template <typename T>
  requires ParseFromArrayMember<T>
bool ParseFromHC(const void* data, int size, T* message) {
  if (data == nullptr || message == nullptr ||
      size < static_cast<int>(sizeof(MessageHeader))) {
    return false;
  }

  MessageHeader header;
  std::memcpy(&header, data, sizeof(header));
  if (!header.is_magic_num_match("BDACBDAC", MessageHeader::kMagicSize)) {
    return false;
  }

  const std::uint32_t content_size = header.content_size();
  const std::size_t remaining =
      static_cast<std::size_t>(size) - sizeof(MessageHeader);
  if (content_size > remaining) {
    return false;
  }

  const auto* content =
      static_cast<const char*>(data) + sizeof(MessageHeader);
  SetTypeName(header.msg_type(), message);
  return ParseFromArray(content, static_cast<int>(content_size), message);
}

template <typename T>
  requires(!ParseFromArrayMember<T>)
bool ParseFromHC(const void* data, int size, T* message) {
  (void)data;
  (void)size;
  (void)message;
  return false;
}

template <typename T>
  requires SerializeToArrayMember<T>
bool SerializeToArray(const T& message, void* data, int size) {
  // Protobuf 的部分版本在空指针上直接进入底层写入逻辑；在统一入口先拦截，
  // 保证 Protobuf、RawMessage 和自定义消息具有相同的无效参数语义。
  if (data == nullptr) {
    return false;
  }
  return message.SerializeToArray(data, size);
}

template <typename T>
  requires(!SerializeToArrayMember<T>)
bool SerializeToArray(const T& message, void* data, int size) {
  (void)message;
  (void)data;
  (void)size;
  return false;
}

template <typename T>
  requires SerializeToStringMember<T>
bool SerializeToString(const T& message, std::string* str) {
  return str != nullptr && message.SerializeToString(str);
}

template <typename T>
  requires(!SerializeToStringMember<T>)
bool SerializeToString(const T& message, std::string* str) {
  (void)message;
  (void)str;
  return false;
}

/**
 * @brief 生成 HC 格式：[MessageHeader][序列化正文]。
 *
 * 原版在写入消息头前没有检查目标缓冲区大小。若 size 小于 sizeof(MessageHeader)
 * 或小于完整消息长度，memcpy 会越界。这里在写任何字节前完成尺寸检查；调用者
 * 通常先用 FullByteSize(message) 准确分配缓冲区。
 */
template <typename T>
  requires SerializeToArrayMember<T>
bool SerializeToHC(const T& message, void* data, int size) {
  const int content_size = ByteSize(message);
  constexpr auto header_size = static_cast<int>(sizeof(MessageHeader));
  if (data == nullptr || content_size < 0 || size < header_size ||
      content_size > size - header_size) {
    return false;
  }

  const std::string type_name = MessageType(message);
  MessageHeader header;
  header.set_msg_type(type_name.data(), type_name.size());
  header.set_content_size(static_cast<std::uint32_t>(content_size));

  auto* output = static_cast<char*>(data);
  std::memcpy(output, &header, sizeof(header));
  return SerializeToArray(message, output + sizeof(header), size - header_size);
}

template <typename T>
  requires(!SerializeToArrayMember<T>)
bool SerializeToHC(const T& message, void* data, int size) {
  (void)message;
  (void)data;
  (void)size;
  return false;
}

template <typename T>
  requires DescriptorStringProvider<T>
void GetDescriptorString(const std::string& type, std::string* desc_str) {
  if (desc_str != nullptr) {
    T::GetDescriptorString(type, desc_str);
  }
}

template <typename T>
  requires(!DescriptorStringProvider<T> && !ProtobufMessage<T>)
void GetDescriptorString(const std::string& type, std::string* desc_str) {
  (void)type;
  (void)desc_str;
}

template <typename T>
  requires(!ProtobufMessage<T>)
void GetDescriptorString(const T& message, std::string* desc_str) {
  (void)message;
  (void)desc_str;
}

/**
 * @brief 通过 T::descriptor() 获取完整类型名。
 *
 * Descriptor 是原版显式传入的第二个模板参数，例如
 * GetFullName<Message, decltype(*Message::descriptor())>()。
 */
template <typename T, typename Descriptor>
std::string GetFullName() {
  if constexpr (FullNameProvider<Descriptor>) {
    return T::descriptor()->full_name();
  } else {
    return typeid(T).name();
  }
}

template <typename T>
std::string GetMessageName() {
  if constexpr (requires {
                  {
                    T::descriptor()->full_name()
                  } -> std::convertible_to<std::string>;
                }) {
    return T::descriptor()->full_name();
  } else if constexpr (requires {
                         {
                           T::descriptor().full_name()
                         } -> std::convertible_to<std::string>;
                       }) {
    return T::descriptor().full_name();
  } else {
    return typeid(T).name();
  }
}

}  // namespace message
}  // namespace cyber

#endif  // CYBER_MESSAGE_MESSAGE_TRAITS_H_
