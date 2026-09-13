#pragma once

#ifndef CYBER_TRANSPORT_SHM_SHM_RECEIVER_H_
#define CYBER_TRANSPORT_SHM_SHM_RECEIVER_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <thread>
#include <utility>
#include <vector>

#include "message/message_traits.h"
#include "transport/receiver/receiver.h"
#include "transport/shm/shm_segment.h"

namespace cyber {
namespace transport {

/**
 * @brief 轮询共享内存 generation，并把 HC 字节解析成 MessageT。
 *
 * 一个 Receiver 只保存自己的 last_generation，因此多个 Receiver 都能观察到
 * 同一个共享内存中的最新消息。轮询线程只负责解析和回调，不参与业务线程调度。
 */
template <typename MessageT>
class ShmReceiver final : public Receiver<MessageT> {
 public:
  using Base = Receiver<MessageT>;

  ShmReceiver(const config::RoleAttributes& attr,
              typename Base::MessageListener listener)
      : Base(attr, std::move(listener)),
        segment_name_(shm::SegmentName<MessageT>(attr.channel_id)) {}

  ~ShmReceiver() override { Disable(); }

  void Enable() override {
    if (enabled_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    if (!segment_.Open(segment_name_)) {
      enabled_.store(false, std::memory_order_release);
      return;
    }
    worker_ = std::jthread(
        [this](const std::stop_token stop_token) {
          Poll(stop_token);
        });
  }

  void Disable() override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    if (worker_.joinable()) {
      worker_.request_stop();
      worker_.join();
    }
    segment_.Reset();
  }

  void Enable(const config::RoleAttributes&) override { Enable(); }
  void Disable(const config::RoleAttributes&) override { Disable(); }

 private:
  void Poll(const std::stop_token stop_token) {
    std::uint64_t last_generation = 0;
    std::vector<char> bytes;

    while (!stop_token.stop_requested()) {
      bool received = false;
      std::uint64_t sender_id = 0;
      std::uint64_t message_seq = 0;

      shm::ShmHeader* header = segment_.Header();
      if (header != nullptr && segment_.LockShared()) {
        const std::uint64_t generation =
            __atomic_load_n(&header->generation, __ATOMIC_ACQUIRE);
        if (generation != last_generation &&
            header->magic == shm::kShmMagic &&
            header->version == shm::kShmVersion &&
            header->payload_size > 0 &&
            header->payload_size <= shm::kMaxMessageBytes) {
          bytes.resize(header->payload_size);
          std::memcpy(bytes.data(), segment_.Payload(),
                      header->payload_size);
          sender_id = header->sender_id;
          message_seq = header->message_seq;
          last_generation = generation;
          received = true;
        }
        segment_.Unlock();
      }

      if (received) {
        auto message = std::make_shared<MessageT>();
        if (message::ParseFromHC(
                bytes.data(), static_cast<int>(bytes.size()),
                message.get())) {
          MessageInfo info;
          info.set_sender_id(sender_id);
          info.set_seq_num(message_seq);
          info.set_timestamp_ns(static_cast<std::uint64_t>(
              std::chrono::steady_clock::now()
                  .time_since_epoch()
                  .count()));
          this->OnNewMessage(message, info);
        }
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
  }

  std::string segment_name_;
  shm::ShmSegment segment_;
  std::atomic<bool> enabled_{false};
  std::jthread worker_;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_SHM_SHM_RECEIVER_H_
