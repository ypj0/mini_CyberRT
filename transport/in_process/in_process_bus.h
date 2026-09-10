#pragma once

#ifndef CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_BUS_H_
#define CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_BUS_H_

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "transport/message/message_info.h"
#include "transport/receiver/receiver.h"

namespace cyber {
namespace transport {

/**
 * @brief 按消息类型隔离的进程内发布订阅总线。
 *
 * 同一 Channel 可以注册多个 Receiver。Transmit 先复制共享指针列表，再在锁外
 * 调用接收回调，避免用户回调重入注册表时发生死锁。
 */
template <typename MessageT>
class InProcessBus {
 public:
  using ReceiverPtr = std::shared_ptr<Receiver<MessageT>>;

  static InProcessBus& Instance() {
    static InProcessBus bus;
    return bus;
  }

  void AddReceiver(const std::uint64_t channel_id,
                   const ReceiverPtr& receiver) {
    if (receiver == nullptr) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    auto& receivers = receivers_[channel_id];
    receivers.erase(std::remove_if(
                        receivers.begin(), receivers.end(),
                        [&](const std::weak_ptr<Receiver<MessageT>>& weak) {
                          auto existing = weak.lock();
                          return existing == nullptr || existing == receiver;
                        }),
                    receivers.end());
    receivers.emplace_back(receiver);
  }

  void RemoveReceiver(const std::uint64_t channel_id,
                      const ReceiverPtr& receiver) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = receivers_.find(channel_id);
    if (it == receivers_.end()) {
      return;
    }
    auto& list = it->second;
    list.erase(
        std::remove_if(
            list.begin(), list.end(),
            [&](const std::weak_ptr<Receiver<MessageT>>& weak) {
              auto existing = weak.lock();
              return existing == nullptr || existing == receiver;
            }),
        list.end());
    if (list.empty()) {
      receivers_.erase(it);
    }
  }

  bool Dispatch(const std::uint64_t channel_id,
                const std::shared_ptr<MessageT>& message,
                const MessageInfo& info) {
    std::vector<ReceiverPtr> receivers;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = receivers_.find(channel_id);
      if (it == receivers_.end()) {
        return false;
      }
      auto& registered = it->second;
      receivers.reserve(registered.size());
      for (auto weak = registered.begin(); weak != registered.end();) {
        auto receiver = weak->lock();
        if (receiver == nullptr) {
          weak = registered.erase(weak);
        } else {
          receivers.emplace_back(std::move(receiver));
          ++weak;
        }
      }
      if (registered.empty()) {
        receivers_.erase(it);
      }
    }

    for (const auto& receiver : receivers) {
      if (receiver != nullptr) {
        receiver->OnNewMessage(message, info);
      }
    }
    return !receivers.empty();
  }

  void Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    receivers_.clear();
  }

 private:
  InProcessBus() = default;

  std::mutex mutex_;
  std::unordered_map<
      std::uint64_t, std::vector<std::weak_ptr<Receiver<MessageT>>>>
      receivers_;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_BUS_H_
