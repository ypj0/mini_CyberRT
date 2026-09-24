#pragma once

#ifndef CYBER_TRANSPORT_TRANSPORT_H_
#define CYBER_TRANSPORT_TRANSPORT_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <utility>

#include <unistd.h>

#include "config/role_attributes.h"
#include "config/transport_config.h"
#include "transport/dispatcher/rtps_dispatcher.h"
#include "transport/in_process/in_process_receiver.h"
#include "transport/in_process/in_process_transmitter.h"
#include "transport/receiver/receiver.h"
#include "transport/receiver/hybrid_receiver.h"
#include "transport/receiver/rtps_receiver.h"
#include "transport/shm/shm_receiver.h"
#include "transport/shm/shm_transmitter.h"
#include "transport/transmitter/hybrid_transmitter.h"
#include "transport/transmitter/rtps_transmitter.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

/**
 * @brief 对齐 CMW Transport 的发送端/接收端创建入口。
 *
 * 支持进程内、POSIX 共享内存、Fast DDS RTPS 和三者组合的 HYBRID。
 */
class Transport {
 public:
  ~Transport() { Shutdown(); }

  static Transport* Instance(bool create_if_needed = true) {
    static std::atomic<Transport*> instance{nullptr};
    static std::once_flag once;
    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }
    std::call_once(once, [] {
      instance.store(new (std::nothrow) Transport(),
                     std::memory_order_release);
    });
    return instance.load(std::memory_order_acquire);
  }

  static void CleanUp() noexcept {}

  void Shutdown() {
    if (shutdown_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }

    if (auto* dispatcher = RtpsDispatcher::Instance(false);
        dispatcher != nullptr) {
      dispatcher->Shutdown();
    }

    rtps::ParticipantPtr participant;
    {
      std::lock_guard<std::mutex> lock(rtps_mutex_);
      participant = std::move(rtps_participant_);
    }
    if (participant != nullptr) {
      participant->Shutdown();
    }
  }

  template <typename MessageT>
  std::shared_ptr<Transmitter<MessageT>> CreateTransmitter(
      const config::RoleAttributes& attr,
      config::OptionalMode mode =
          config::OptionalMode::kRtps) {
    if (IsShutdown() || attr.channel_id == 0) {
      return nullptr;
    }
    switch (mode) {
      case config::OptionalMode::kIntraProcess:
        return std::make_shared<InProcessTransmitter<MessageT>>(attr);
      case config::OptionalMode::kShm:
        return std::make_shared<ShmTransmitter<MessageT>>(attr);
      case config::OptionalMode::kRtps: {
        auto participant = EnsureRtpsParticipant();
        if (participant == nullptr) {
          return nullptr;
        }
        auto transmitter =
            std::make_shared<RtpsTransmitter<MessageT>>(
                attr, participant);
        transmitter->Enable();
        return transmitter->IsEnabled() ? transmitter : nullptr;
      }
      case config::OptionalMode::kHybrid: {
        auto participant = EnsureRtpsParticipant();
        if (participant == nullptr) {
          return nullptr;
        }
        auto transmitter =
            std::make_shared<HybridTransmitter<MessageT>>(
                attr, participant);
        transmitter->Enable();
        return transmitter;
      }
      default:
        return nullptr;
    }
  }

  template <typename MessageT>
  std::shared_ptr<Receiver<MessageT>> CreateReceiver(
      const config::RoleAttributes& attr,
      typename Receiver<MessageT>::MessageListener listener,
      config::OptionalMode mode =
          config::OptionalMode::kRtps) {
    if (IsShutdown() || attr.channel_id == 0 ||
        !listener) {
      return nullptr;
    }
    switch (mode) {
      case config::OptionalMode::kIntraProcess:
        return std::make_shared<InProcessReceiver<MessageT>>(
            attr, std::move(listener));
      case config::OptionalMode::kShm:
        return std::make_shared<ShmReceiver<MessageT>>(
            attr, std::move(listener));
      case config::OptionalMode::kRtps: {
        auto participant = EnsureRtpsParticipant();
        if (participant == nullptr) {
          return nullptr;
        }
        return std::make_shared<RtpsReceiver<MessageT>>(
            attr, std::move(listener));
      }
      case config::OptionalMode::kHybrid: {
        if (EnsureRtpsParticipant() == nullptr) {
          return nullptr;
        }
        return std::make_shared<HybridReceiver<MessageT>>(
            attr, std::move(listener));
      }
      default:
        return nullptr;
    }
  }

 private:
  Transport() = default;
  Transport(const Transport&) = delete;
  Transport& operator=(const Transport&) = delete;

  bool IsShutdown() const noexcept {
    return shutdown_.load(std::memory_order_acquire);
  }

  rtps::ParticipantPtr EnsureRtpsParticipant() {
    std::lock_guard<std::mutex> lock(rtps_mutex_);
    if (rtps_participant_ != nullptr) {
      return rtps_participant_;
    }

    static std::atomic<std::uint64_t> participant_counter{1};
    const std::string name =
        "cyber_transport_" + std::to_string(::getpid()) + "_" +
        std::to_string(participant_counter.fetch_add(
            1, std::memory_order_relaxed));
    auto participant = std::make_shared<rtps::Participant>(name);
    if (participant->Get() == nullptr) {
      return nullptr;
    }

    RtpsDispatcher::Instance()->set_participant(participant);
    rtps_participant_ = std::move(participant);
    return rtps_participant_;
  }

  std::atomic<bool> shutdown_{false};
  std::mutex rtps_mutex_;
  rtps::ParticipantPtr rtps_participant_;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_TRANSPORT_H_
