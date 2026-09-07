#pragma once

#ifndef CYBER_MESSAGE_MESSAGE_HEADER_H_
#define CYBER_MESSAGE_MESSAGE_HEADER_H_

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace cyber {
namespace message {

/**
 * @brief CyberRT HC（header + content）格式的固定消息头。
 *
 * 消息头总大小为 192 字节，采用固定的网络字节序（大端），不直接复制
 * MessageHeader 对象来跨平台传输。SerializeToHC 会把本对象逐字节写入缓冲区，
 * ParseFromHC 再逐字节读出，因此不同主机端序下得到的字段值一致。
 *
 * 布局保持原版 CyberRT 的 wire format：
 * - 8 字节 magic：BDACBDAC
 * - 8 字节 seq、timestamp_ns、src_id、dst_id
 * - 129 字节 msg_type，最多保存 128 字节并以 '\0' 结尾
 * - 19 字节保留区
 * - 4 字节 content_size
 */
class MessageHeader {
 public:
  static constexpr std::size_t kMagicSize = 8;
  static constexpr std::size_t kMsgTypeSize = 129;
  static constexpr std::size_t kReservedSize = 19;

  MessageHeader() noexcept {
    reset_magic_num();
    reset_seq();
    reset_timestamp_ns();
    reset_src_id();
    reset_dst_id();
    reset_msg_type();
    reset_res();
    reset_content_size();
  }

  /**
   * @brief 检查一段数据是否以规定的 magic 开头。
   *
   * other_len 必须恰好为 8；仅比较前 8 字节会让调用方误以为较长的数据也合法。
   */
  bool is_magic_num_match(const char* other, std::size_t other_len) const
      noexcept {
    return other != nullptr && other_len == magic_num_.size() &&
           std::memcmp(magic_num_.data(), other, magic_num_.size()) == 0;
  }

  void reset_magic_num() noexcept {
    magic_num_ = {'B', 'D', 'A', 'C', 'B', 'D', 'A', 'C'};
  }

  std::uint64_t seq() const noexcept { return Decode64(seq_.data()); }
  void set_seq(std::uint64_t seq) noexcept {
    Encode64(seq, seq_.data());
  }
  void reset_seq() noexcept { seq_.fill('\0'); }

  std::uint64_t timestamp_ns() const noexcept {
    return Decode64(timestamp_ns_.data());
  }
  void set_timestamp_ns(std::uint64_t timestamp_ns) noexcept {
    Encode64(timestamp_ns, timestamp_ns_.data());
  }
  void reset_timestamp_ns() noexcept { timestamp_ns_.fill('\0'); }

  std::uint64_t src_id() const noexcept { return Decode64(src_id_.data()); }
  void set_src_id(std::uint64_t src_id) noexcept {
    Encode64(src_id, src_id_.data());
  }
  void reset_src_id() noexcept { src_id_.fill('\0'); }

  std::uint64_t dst_id() const noexcept { return Decode64(dst_id_.data()); }
  void set_dst_id(std::uint64_t dst_id) noexcept {
    Encode64(dst_id, dst_id_.data());
  }
  void reset_dst_id() noexcept { dst_id_.fill('\0'); }

  /**
   * @brief 返回以 '\0' 为结尾的消息类型字符串。
   *
   * 返回的指针由当前 MessageHeader 对象持有，对象销毁后不能继续使用。
   */
  const char* msg_type() const noexcept { return msg_type_.data(); }

  /**
   * @brief 写入消息类型；过长内容会被截断到 128 字节。
   *
   * 原版允许 msg_type 为空字符串。空输入不做修改，这与 CyberRT 原有行为一致。
   */
  void set_msg_type(const char* msg_type, std::size_t msg_type_len) noexcept {
    if (msg_type == nullptr || msg_type_len == 0) {
      return;
    }

    const std::size_t copy_len =
        msg_type_len < msg_type_.size() ? msg_type_len : msg_type_.size() - 1;
    reset_msg_type();
    std::memcpy(msg_type_.data(), msg_type, copy_len);
  }

  void reset_msg_type() noexcept { msg_type_.fill('\0'); }
  void reset_res() noexcept { res_.fill('\0'); }

  std::uint32_t content_size() const noexcept {
    return Decode32(content_size_.data());
  }
  void set_content_size(std::uint32_t content_size) noexcept {
    Encode32(content_size, content_size_.data());
  }
  void reset_content_size() noexcept { content_size_.fill('\0'); }

 private:
  // 显式按大端写字节，不依赖主机端序，也避免把结构体整体 memcpy 当作
  // 跨平台协议格式。char 是字节容器，位移时先转换为无符号整数。
  static void Encode32(std::uint32_t value, char* output) noexcept {
    output[0] = static_cast<char>((value >> 24U) & 0xFFU);
    output[1] = static_cast<char>((value >> 16U) & 0xFFU);
    output[2] = static_cast<char>((value >> 8U) & 0xFFU);
    output[3] = static_cast<char>(value & 0xFFU);
  }

  static void Encode64(std::uint64_t value, char* output) noexcept {
    Encode32(static_cast<std::uint32_t>(value >> 32U), output);
    Encode32(static_cast<std::uint32_t>(value & 0xFFFFFFFFULL), output + 4);
  }

  static std::uint32_t Decode32(const char* input) noexcept {
    const auto byte = [](char value) {
      return static_cast<std::uint32_t>(static_cast<unsigned char>(value));
    };
    return (byte(input[0]) << 24U) | (byte(input[1]) << 16U) |
           (byte(input[2]) << 8U) | byte(input[3]);
  }

  static std::uint64_t Decode64(const char* input) noexcept {
    return (static_cast<std::uint64_t>(Decode32(input)) << 32U) |
           Decode32(input + 4);
  }

  std::array<char, kMagicSize> magic_num_{};
  std::array<char, 8> seq_{};
  std::array<char, 8> timestamp_ns_{};
  std::array<char, 8> src_id_{};
  std::array<char, 8> dst_id_{};
  std::array<char, kMsgTypeSize> msg_type_{};
  std::array<char, kReservedSize> res_{};
  std::array<char, 4> content_size_{};
};

// HC 格式直接把 MessageHeader 的 192 字节写入缓冲区，因此必须保证布局是
// 连续、无虚表且可逐字节复制。后面两项是编译期检查，而不是运行时开销。
static_assert(std::is_standard_layout_v<MessageHeader>);
static_assert(std::is_trivially_copyable_v<MessageHeader>);
static_assert(sizeof(MessageHeader) == 192);

}  // namespace message
}  // namespace cyber

#endif  // CYBER_MESSAGE_MESSAGE_HEADER_H_
