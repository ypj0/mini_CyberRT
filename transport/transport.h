#pragma once

#ifndef CYBER_TRANSPORT_TRANSPORT_H_
#define CYBER_TRANSPORT_TRANSPORT_H_

#include <atomic>
#include <memory>
#include <mutex>
#include <new>
#include <utility>

#include "config/role_attributes.h"
#include "config/transport_config.h"
#include "transport/in_process/in_process_receiver.h"
#include "transport/in_process/in_process_transmitter.h"
#include "transport/receiver/receiver.h"
#include "transport/shm/shm_receiver.h"
#include "transport/shm/shm_transmitter.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

/**
 * @brief 对齐 CMW Transport 的发送端/接收端创建入口。
 *
 * 当前支持进程内传输和 POSIX 共享内存。RTPS/HYBRID 返回 nullptr，不冒充
 * 已经实现，后续可在相同工厂接口下增加真实网络后端。
 */
class Transport {
 public:
  ~Transport() = default;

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
    shutdown_.store(true, std::memory_order_release);
  }

  template <typename MessageT>
  std::shared_ptr<Transmitter<MessageT>> CreateTransmitter(
      const config::RoleAttributes& attr,
      config::OptionalMode mode =
          config::OptionalMode::kIntraProcess) {
    if (IsShutdown() || attr.channel_id == 0) {
      return nullptr;
    }
    switch (mode) {
      case config::OptionalMode::kIntraProcess:
        return std::make_shared<InProcessTransmitter<MessageT>>(attr);
      case config::OptionalMode::kShm:
        return std::make_shared<ShmTransmitter<MessageT>>(attr);
      default:
        return nullptr;
    }
  }

  template <typename MessageT>
  std::shared_ptr<Receiver<MessageT>> CreateReceiver(
      const config::RoleAttributes& attr,
      typename Receiver<MessageT>::MessageListener listener,
      config::OptionalMode mode =
          config::OptionalMode::kIntraProcess) {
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

  std::atomic<bool> shutdown_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_TRANSPORT_H_
