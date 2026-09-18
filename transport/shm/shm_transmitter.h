#pragma once

#ifndef CYBER_TRANSPORT_SHM_SHM_TRANSMITTER_H_
#define CYBER_TRANSPORT_SHM_SHM_TRANSMITTER_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "message/message_traits.h"
#include "transport/shm/shm_segment.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

/**
 * @brief 通过 POSIX 共享内存环形队列发布消息。
 *
 * 序列化仍使用项目统一的 message_traits 和 HC 字节格式。共享内存传输层只
 * 看到字节和 MessageInfo，不依赖 MessageT 必须是 Protobuf 生成类。
 */
template <typename MessageT>
class ShmTransmitter final : public Transmitter<MessageT> {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;

  explicit ShmTransmitter(const config::RoleAttributes& attr)
      : Transmitter<MessageT>(attr),
        segment_name_(shm::SegmentName<MessageT>(attr.channel_id)) {
    enabled_.store(segment_.Open(segment_name_),
                   std::memory_order_release);
  }

  ~ShmTransmitter() override { Disable(); }

  void Enable() override {
    if (enabled_.load(std::memory_order_acquire) ||
        segment_.IsOpen()) {
      enabled_.store(true, std::memory_order_release);
      return;
    }
    enabled_.store(segment_.Open(segment_name_),
                   std::memory_order_release);
  }

  void Disable() override {
    enabled_.store(false, std::memory_order_release);
    segment_.Reset();
  }

  bool Transmit(const MessagePtr& message,
                const MessageInfo& message_info) override {
    if (!enabled_.load(std::memory_order_acquire) ||
        message == nullptr || !segment_.IsOpen()) {
      return false;
    }

    const int message_size = message::FullByteSize(*message);
    if (message_size <= 0 ||
        static_cast<std::size_t>(message_size) >
            shm::kMaxMessageBytes) {
      return false;
    }

    std::vector<char> serialized(
        static_cast<std::size_t>(message_size));
    if (!message::SerializeToHC(
            *message, serialized.data(),
            static_cast<int>(serialized.size()))) {
      return false;
    }

    std::uint64_t timestamp_ns = message_info.timestamp_ns();
    if (timestamp_ns == 0) {
      timestamp_ns = static_cast<std::uint64_t>(
          std::chrono::steady_clock::now()
              .time_since_epoch()
              .count());
    }

    return segment_.Publish(
        serialized.data(), serialized.size(),
        this->id().HashValue(), message_info.seq_num(),
        timestamp_ns);
  }

 private:
  std::string segment_name_;
  shm::ShmSegment segment_;
  std::atomic<bool> enabled_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_SHM_SHM_TRANSMITTER_H_
