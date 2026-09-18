#pragma once

#ifndef CYBER_TRANSPORT_SHM_SHM_RECEIVER_H_
#define CYBER_TRANSPORT_SHM_SHM_RECEIVER_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "message/message_traits.h"
#include "transport/receiver/receiver.h"
#include "transport/shm/shm_segment.h"

namespace cyber {
namespace transport {

/**
 * @brief 从共享内存环形队列读取消息并调用 Receiver 回调。
 *
 * Receiver 自己保存下一次读取的 sequence。它只在 Enable 时把游标放到
 * “当前最新消息之后”，因此订阅建立前写入的历史消息不会伪装成实时回调。
 * 慢 Receiver 落后超过环形槽数量时会跳到最旧保留消息，行为与 ChannelBuffer
 * 的覆盖式读取一致。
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

    const std::uint64_t initial_sequence =
        segment_.LatestSequence() + 1U;
    try {
      worker_ = std::jthread(
          [this, initial_sequence](
              const std::stop_token stop_token) {
            ReceiveLoop(stop_token, initial_sequence);
          });
    } catch (...) {
      segment_.Reset();
      enabled_.store(false, std::memory_order_release);
      throw;
    }
  }

  void Disable() override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    if (worker_.joinable()) {
      worker_.request_stop();
      // 唤醒可能阻塞在 sem_timedwait 上的本进程读取线程。其他 Receiver
      // 收到这次多余提醒后会立即重新检查队列，不会产生额外消息。
      (void)segment_.Notify();
      worker_.join();
    }
    segment_.Reset();
  }

  void Enable(const config::RoleAttributes&) override { Enable(); }
  void Disable(const config::RoleAttributes&) override { Disable(); }

 private:
  void ReceiveLoop(const std::stop_token stop_token,
                   std::uint64_t next_sequence) {
    std::vector<char> payload;

    while (!stop_token.stop_requested()) {
      bool made_progress = false;

      // 一次醒来排空当前仍保留的消息，但限制循环次数，使连续写入时仍能
      // 及时观察 stop_token。
      for (std::size_t count = 0;
           count < shm::kRingSlotCount * 2U &&
           !stop_token.stop_requested();
           ++count) {
        shm::ReadMetadata metadata;
        std::uint64_t oldest_sequence = 0;
        const shm::ReadStatus status = segment_.Read(
            next_sequence, &payload, &metadata, &oldest_sequence);
        if (status == shm::ReadStatus::kNotReady ||
            status == shm::ReadStatus::kBusy) {
          break;
        }
        if (status == shm::ReadStatus::kOverwritten) {
          next_sequence = oldest_sequence;
          made_progress = true;
          continue;
        }
        if (status == shm::ReadStatus::kCorrupt) {
          ++next_sequence;
          continue;
        }

        ++next_sequence;
        made_progress = true;

        auto message = std::make_shared<MessageT>();
        if (!message::ParseFromHC(
                payload.data(), static_cast<int>(payload.size()),
                message.get())) {
          continue;
        }

        MessageInfo info;
        info.set_sender_id(metadata.sender_id);
        info.set_seq_num(metadata.message_seq);
        info.set_timestamp_ns(metadata.timestamp_ns);
        this->OnNewMessage(message, info);
      }

      if (!made_progress && !stop_token.stop_requested()) {
        // 正常路径由信号量立即唤醒；100ms 仅作为通知异常时的安全兜底。
        (void)segment_.WaitForNotification(100);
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
