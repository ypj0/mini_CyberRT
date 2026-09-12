#pragma once

#ifndef CYBER_NODE_SUBSCRIBER_H_
#define CYBER_NODE_SUBSCRIBER_H_

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "blocker/blocker.h"
#include "discovery/topology_manager.h"
#include "node/subscriber_base.h"
#include "transport/receiver/receiver.h"
#include "transport/transport.h"

namespace cyber {

template <typename MessageT>
using CallbackFunc =
    std::function<void(const std::shared_ptr<MessageT>&)>;

inline constexpr std::uint32_t kDefaultPendingQueueSize = 1;

/**
 * @brief CMW 风格订阅端。
 *
 * 当前接收路径直接执行：
 *
 * Transport Receiver
 * → Subscriber::Enqueue
 * → Blocker 保存最近消息
 * → 用户回调
 *
 * CMW 原版还会用 DataVisitor/Coroutine 调度回调。当前项目优先保留订阅端的
 * 外部功能和生命周期接口，后续需要实时线程调度时可以在 Receiver 回调中改为
 * DataDispatcher + DataProcessor。
 */
template <typename MessageT>
class Subscriber final : public SubscriberBase {
 public:
  using BlockerPtr = std::unique_ptr<blocker::Blocker<MessageT>>;
  using ReceiverPtr = std::shared_ptr<transport::Receiver<MessageT>>;

  explicit Subscriber(
      config::RoleAttributes role_attr,
      CallbackFunc<MessageT> callback = nullptr,
      std::uint32_t pending_queue_size =
          kDefaultPendingQueueSize)
      : SubscriberBase(std::move(role_attr)),
        callback_(std::move(callback)),
        pending_queue_size_(pending_queue_size) {
    blocker_ = std::make_unique<blocker::Blocker<MessageT>>(
        blocker::BlockerAttr(role_attr_.qos_profile.depth,
                             role_attr_.channel_name));
  }

  ~Subscriber() override { Shutdown(); }

  bool Init() override {
    ReceiverPtr receiver;
    std::shared_ptr<discovery::ChannelManager> channel_manager;
    {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      if (initialized_.load(std::memory_order_acquire)) {
        return true;
      }
      if (initializing_) {
        return false;
      }
      initializing_ = true;

      receiver =
          transport::Transport::Instance()->CreateReceiver<MessageT>(
              role_attr_,
              [this](const std::shared_ptr<MessageT>& message,
                     const transport::MessageInfo&,
                     const config::RoleAttributes&) {
                Enqueue(message);
              });
      if (receiver == nullptr) {
        initializing_ = false;
        return false;
      }
      channel_manager =
          discovery::TopologyManager::Instance()->channel_manager();
    }

    if (!channel_manager->Join(role_attr_, config::ROLE_READER)) {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      initializing_ = false;
      return false;
    }
    receiver->Enable();

    {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      receiver_ = std::move(receiver);
      channel_manager_ = std::move(channel_manager);
      initializing_ = false;
      initialized_.store(true, std::memory_order_release);
    }
    return true;
  }

  void Shutdown() override {
    ReceiverPtr receiver;
    std::shared_ptr<discovery::ChannelManager> channel_manager;
    {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      if (!initialized_.exchange(false, std::memory_order_acq_rel)) {
        return;
      }
      receiver = std::move(receiver_);
      channel_manager = std::move(channel_manager_);
    }
    if (receiver != nullptr) {
      receiver->Disable();
    }
    if (channel_manager != nullptr) {
      channel_manager->Leave(role_attr_, config::ROLE_READER);
    }
  }

  void Enqueue(const std::shared_ptr<MessageT>& message) {
    if (message == nullptr) {
      return;
    }

    const auto now = std::chrono::steady_clock::now()
                         .time_since_epoch()
                         .count();
    const std::int64_t previous =
        latest_receive_ns_.exchange(now, std::memory_order_acq_rel);
    if (previous != 0) {
      receive_interval_ns_.store(now - previous,
                                 std::memory_order_release);
    }

    blocker_->Publish(message);
    if (callback_) {
      callback_(message);
    }
  }

  void Observe() override { blocker_->Observe(); }
  void ClearData() override {
    blocker_->ClearPublished();
    blocker_->ClearObserved();
  }
  bool Empty() const override { return blocker_->IsObservedEmpty(); }
  bool HasReceived() const override {
    return !blocker_->IsPublishedEmpty();
  }

  bool HasPublisher() const override {
    auto manager = ChannelManagerSnapshot();
    return manager != nullptr &&
           manager->HasWriter(role_attr_.channel_name);
  }

  void GetPublishers(
      std::vector<config::RoleAttributes>* publishers) const override {
    if (publishers == nullptr) {
      return;
    }
    auto manager = ChannelManagerSnapshot();
    if (manager == nullptr) {
      publishers->clear();
      return;
    }
    manager->GetWritersOfChannel(role_attr_.channel_name, publishers);
  }
  std::uint32_t PendingQueueSize() const override {
    return pending_queue_size_;
  }

  double GetDelaySec() const override {
    const std::int64_t latest =
        latest_receive_ns_.load(std::memory_order_acquire);
    if (latest == 0) {
      return -1.0;
    }

    const std::int64_t now = std::chrono::steady_clock::now()
                                 .time_since_epoch()
                                 .count();
    const std::int64_t interval =
        receive_interval_ns_.load(std::memory_order_acquire);
    return std::chrono::duration<double>(
               std::chrono::nanoseconds(
                   std::max<std::int64_t>(now - latest, interval)))
        .count();
  }

  void SetHistoryDepth(const std::uint32_t depth) {
    blocker_->set_capacity(depth);
  }
  std::uint32_t GetHistoryDepth() const {
    return static_cast<std::uint32_t>(blocker_->capacity());
  }

  using Iterator =
      typename blocker::Blocker<MessageT>::Iterator;
  Iterator Begin() const { return blocker_->ObservedBegin(); }
  Iterator End() const { return blocker_->ObservedEnd(); }

  std::shared_ptr<MessageT> GetLatestObserved() const {
    return blocker_->GetLatestObservedPtr();
  }
  std::shared_ptr<MessageT> GetOldestObserved() const {
    return blocker_->GetOldestObservedPtr();
  }

 private:
  std::shared_ptr<discovery::ChannelManager>
  ChannelManagerSnapshot() const {
    std::lock_guard<std::mutex> lock(lifecycle_mutex_);
    return channel_manager_;
  }

  mutable std::mutex lifecycle_mutex_;
  bool initializing_ = false;
  CallbackFunc<MessageT> callback_;
  std::uint32_t pending_queue_size_;
  ReceiverPtr receiver_;
  std::shared_ptr<discovery::ChannelManager> channel_manager_;
  BlockerPtr blocker_;
  std::atomic<std::int64_t> latest_receive_ns_{0};
  std::atomic<std::int64_t> receive_interval_ns_{0};
};

}  // namespace cyber

#endif  // CYBER_NODE_SUBSCRIBER_H_
