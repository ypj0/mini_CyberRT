#pragma once

#ifndef CYBER_TRANSPORT_HYBRID_TRANSMITTER_H_
#define CYBER_TRANSPORT_HYBRID_TRANSMITTER_H_

#include <atomic>
#include <memory>
#include <utility>
#include <vector>

#include "transport/in_process/in_process_transmitter.h"
#include "transport/rtps/participant.h"
#include "transport/shm/shm_transmitter.h"
#include "transport/transmitter/rtps_transmitter.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

/**
 * @brief 同时向进程内、SHM 和 RTPS 后端发送消息。
 *
 * 一个 HYBRID Receiver 会覆盖这三种后端，并按 sender_id + seq_num 去重。
 * 因而同一个进程只收到一次回调，而同主机跨进程可由 SHM/RTPS 交付，跨主机由
 * RTPS 交付。接收端去重使这种“多后端发送”对上层保持单条消息语义。
 */
template <typename MessageT>
class HybridTransmitter final : public Transmitter<MessageT> {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;
  using Underlying = Transmitter<MessageT>;

  HybridTransmitter(config::RoleAttributes attr,
                    rtps::ParticipantPtr participant)
      : Transmitter<MessageT>(attr) {
    config::RoleAttributes backend_attr = this->attr_;
    // 三个后端必须携带同一个发送者身份，Receiver 才能识别它们发送的是同一条
    // 消息。若调用方没有提供 attr.id，则复用 HybridTransmitter 的 Identity，
    // 该 Identity 在当前进程内唯一，也不会与其他进程的默认身份碰撞。
    backend_attr.id = this->id().HashValue();
    backends_.emplace_back(
        std::make_shared<InProcessTransmitter<MessageT>>(
            backend_attr));
    backends_.emplace_back(
        std::make_shared<ShmTransmitter<MessageT>>(
            backend_attr));
    backends_.emplace_back(
        std::make_shared<RtpsTransmitter<MessageT>>(
            backend_attr, std::move(participant)));
  }

  void Enable() override {
    for (const auto& backend : backends_) {
      backend->Enable();
    }
    enabled_.store(true, std::memory_order_release);
  }

  void Disable() override {
    enabled_.store(false, std::memory_order_release);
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

  bool Transmit(const MessagePtr& message,
                const MessageInfo& message_info) override {
    if (!enabled_.load(std::memory_order_acquire) ||
        message == nullptr) {
      return false;
    }

    bool delivered = false;
    // 不因某个后端当前不可用而放弃其他后端。例如 RTPS 尚未完成发现时，
    // 进程内或 SHM 仍可以正常交付。
    for (const auto& backend : backends_) {
      delivered =
          backend->Transmit(message, message_info) || delivered;
    }
    return delivered;
  }

 private:
  std::vector<std::shared_ptr<Underlying>> backends_;
  std::atomic<bool> enabled_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_HYBRID_TRANSMITTER_H_
