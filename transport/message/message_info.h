#pragma once

#ifndef CYBER_TRANSPORT_MESSAGE_MESSAGE_INFO_H_
#define CYBER_TRANSPORT_MESSAGE_MESSAGE_INFO_H_

#include <cstdint>

#include "transport/common/identity.h"

namespace cyber {
namespace transport {

/**
 * @brief 随消息传递的传输元数据。
 *
 * 它不属于业务 Message，不参与序列化后的正文，但会一起交给 Receiver 回调，
 * 用于标识发送者、消息序号和接收时间。
 */
class MessageInfo {
 public:
  MessageInfo() = default;
  MessageInfo(const Identity& sender_id,
              const std::uint64_t seq_num)
      : sender_id_(sender_id.HashValue()), seq_num_(seq_num) {}

  std::uint64_t sender_id() const noexcept { return sender_id_; }
  void set_sender_id(const Identity& sender_id) noexcept {
    sender_id_ = sender_id.HashValue();
  }
  void set_sender_id(const std::uint64_t value) noexcept {
    sender_id_ = value;
  }

  std::uint64_t seq_num() const noexcept { return seq_num_; }
  void set_seq_num(const std::uint64_t value) noexcept {
    seq_num_ = value;
  }

  std::uint64_t timestamp_ns() const noexcept { return timestamp_ns_; }
  void set_timestamp_ns(const std::uint64_t value) noexcept {
    timestamp_ns_ = value;
  }

 private:
  std::uint64_t sender_id_ = 0;
  std::uint64_t seq_num_ = 0;
  std::uint64_t timestamp_ns_ = 0;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_MESSAGE_MESSAGE_INFO_H_
