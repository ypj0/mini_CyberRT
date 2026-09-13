#pragma once

#ifndef CYBER_TRANSPORT_SHM_SHM_TRANSMITTER_H_
#define CYBER_TRANSPORT_SHM_SHM_TRANSMITTER_H_

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "message/message_traits.h"
#include "transport/shm/shm_segment.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

/**
 * @brief 通过 POSIX 共享内存发布最近消息。
 *
 * MessageT 必须满足 message_traits 的序列化接口。每次发送使用与普通
 * Transport 相同的 HC 字节格式；共享内存只保存最新一条消息，因此 capacity
 * 更大的历史窗口仍由 Subscriber 的 Blocker 维护。
 */
template <typename MessageT>
class ShmTransmitter final : public Transmitter<MessageT> {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;

  explicit ShmTransmitter(const config::RoleAttributes& attr)
      : Transmitter<MessageT>(attr),
        segment_name_(shm::SegmentName<MessageT>(attr.channel_id)) {
    segment_.Open(segment_name_);
  }

  void Enable() override {
    enabled_.store(true, std::memory_order_release);
  }
  void Disable() override {
    enabled_.store(false, std::memory_order_release);
  }

  bool Transmit(const MessagePtr& message,
                const MessageInfo& message_info) override {
    if (!enabled_.load(std::memory_order_acquire) ||
        message == nullptr) {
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

    shm::ShmHeader* header = segment_.Header();
    if (header == nullptr || !segment_.LockExclusive()) {
      return false;
    }

    header->magic = shm::kShmMagic;
    header->version = shm::kShmVersion;
    header->sender_id = this->id().HashValue();
    header->message_seq = message_info.seq_num();
    header->payload_size =
        static_cast<std::uint32_t>(serialized.size());
    std::memcpy(segment_.Payload(), serialized.data(),
                serialized.size());

    const std::uint64_t next_generation =
        __atomic_load_n(&header->generation, __ATOMIC_RELAXED) + 1U;
    __atomic_store_n(&header->generation, next_generation,
                     __ATOMIC_RELEASE);
    segment_.Unlock();
    return true;
  }

 private:
  std::string segment_name_;
  shm::ShmSegment segment_;
  std::atomic<bool> enabled_{true};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_SHM_SHM_TRANSMITTER_H_
