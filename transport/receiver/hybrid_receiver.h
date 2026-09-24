#pragma once

#ifndef CYBER_TRANSPORT_HYBRID_RECEIVER_H_
#define CYBER_TRANSPORT_HYBRID_RECEIVER_H_

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

#include "transport/in_process/in_process_receiver.h"
#include "transport/receiver/receiver.h"
#include "transport/receiver/rtps_receiver.h"
#include "transport/shm/shm_receiver.h"

namespace cyber {
namespace transport {

/**
 * @brief 聚合进程内、SHM 和 RTPS 三种 Receiver，并过滤重复副本。
 *
 * 每条消息用 sender_id 和 seq_num 标识。HYBRID Transmitter 会把同一消息交给
 * 多个后端，Receiver 可能在短时间内从多个来源看到它；这里保留最近 256 个
 * 标识，只让第一次到达的副本进入上层回调。
 */
template <typename MessageT>
class HybridReceiver final : public Receiver<MessageT> {
 public:
  using Base = Receiver<MessageT>;
  using MessagePtr = std::shared_ptr<MessageT>;
  using Underlying = Receiver<MessageT>;

  HybridReceiver(const config::RoleAttributes& attr,
                 typename Base::MessageListener listener)
      : Base(attr, std::move(listener)),
        recent_(std::make_shared<RecentMessages>()) {
    const config::RoleAttributes backend_attr = this->attr_;
    auto on_message =
        [this, recent = recent_](
            const MessagePtr& message,
            const MessageInfo& message_info,
            const config::RoleAttributes&) {
          if (recent->Accept(message_info)) {
            this->OnNewMessage(message, message_info);
          }
        };

    backends_.emplace_back(
        std::make_shared<InProcessReceiver<MessageT>>(
            backend_attr, on_message));
    backends_.emplace_back(
        std::make_shared<ShmReceiver<MessageT>>(
            backend_attr, on_message));
    backends_.emplace_back(
        std::make_shared<RtpsReceiver<MessageT>>(
            backend_attr, on_message));
  }

  ~HybridReceiver() override { Disable(); }

  void Enable() override {
    if (enabled_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    for (const auto& backend : backends_) {
      backend->Enable();
    }
  }

  void Disable() override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    for (const auto& backend : backends_) {
      backend->Disable();
    }
  }

  void Enable(const config::RoleAttributes& attr) override {
    if (enabled_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    for (const auto& backend : backends_) {
      backend->Enable(attr);
    }
  }

  void Disable(const config::RoleAttributes& attr) override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    for (const auto& backend : backends_) {
      backend->Disable(attr);
    }
  }

 private:
  class RecentMessages {
   public:
    bool Accept(const MessageInfo& info) {
      const Key key{info.sender_id(), info.seq_num()};
      std::lock_guard<std::mutex> lock(mutex_);
      if (std::find(keys_.begin(), keys_.end(), key) !=
          keys_.end()) {
        return false;
      }
      keys_.emplace_back(key);
      if (keys_.size() > kWindowSize) {
        keys_.pop_front();
      }
      return true;
    }

   private:
    struct Key {
      std::uint64_t sender_id = 0;
      std::uint64_t sequence = 0;

      bool operator==(const Key& other) const noexcept {
        return sender_id == other.sender_id &&
               sequence == other.sequence;
      }
    };

    static constexpr std::size_t kWindowSize = 256U;
    std::mutex mutex_;
    std::deque<Key> keys_;
  };

  std::shared_ptr<RecentMessages> recent_;
  std::vector<std::shared_ptr<Underlying>> backends_;
  std::atomic<bool> enabled_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_HYBRID_RECEIVER_H_
