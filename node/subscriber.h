#pragma once

#ifndef CYBER_NODE_SUBSCRIBER_H_
#define CYBER_NODE_SUBSCRIBER_H_

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "blocker/blocker.h"
#include "common/log.h"
#include "data/data_dispatcher.h"
#include "data/data_visitor.h"
#include "discovery/topology_manager.h"
#include "node/subscriber_base.h"
#include "scheduler/data_processor.h"
#include "scheduler/runtime.h"
#include "transport/receiver/receiver.h"
#include "transport/transport.h"

namespace cyber {

template <typename MessageT>
using CallbackFunc =
    std::function<void(const std::shared_ptr<MessageT>&)>;

inline constexpr std::uint32_t kDefaultPendingQueueSize = 1;

/**
 * @brief CMW 风格订阅端，并接入项目改进后的 C++20 协程调度路径。
 *
 * 接收线程只执行 DataDispatcher 写缓存：
 *
 * Transport Receiver
 * → DataDispatcher
 * → CacheBuffer / DataNotifier
 * → DataProcessor 协程恢复
 * → Blocker、Subscriber 回调
 *
 * 因此 RTPS/SHM 的接收线程不会直接被耗时业务回调占用，与 CMW 原版使用
 * DataVisitor + Scheduler 的架构边界一致。
 */
template <typename MessageT>
class Subscriber final : public SubscriberBase {
 public:
  using BlockerPtr = std::unique_ptr<blocker::Blocker<MessageT>>;
  using ReceiverPtr = std::shared_ptr<transport::Receiver<MessageT>>;
  using VisitorPtr = std::shared_ptr<data::DataVisitor<MessageT>>;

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
    {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      if (initialized_.load(std::memory_order_acquire)) {
        return true;
      }
      if (initializing_) {
        return false;
      }
      initializing_ = true;
    }

    VisitorPtr visitor;
    scheduler::TaskHandle task;
    ReceiverPtr receiver;
    std::shared_ptr<discovery::ChannelManager> channel_manager;

    auto Fail = [this] {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      initializing_ = false;
      return false;
    };

    try {
      visitor = std::make_shared<data::DataVisitor<MessageT>>(
          role_attr_.channel_id, pending_queue_size_);

      const std::string task_name =
          role_attr_.node_name + "_" + role_attr_.channel_name +
          "_" + std::to_string(role_attr_.id);
      task = scheduler::CoroutineRuntime::Instance()
                 ->scheduler()
                 .CreateTask(
                     task_name,
                     [this, visitor](
                         std::shared_ptr<coroutine::TaskContext>
                             context) {
                       return scheduler::RunDataProcessor<MessageT>(
                           visitor, std::move(context),
                           [this](const std::shared_ptr<MessageT>& message) {
                             HandleMessage(message);
                           });
                     });
      if (!task.Valid()) {
        return Fail();
      }

      const std::uint64_t channel_id = role_attr_.channel_id;
      receiver =
          transport::Transport::Instance()->CreateReceiver<MessageT>(
              role_attr_,
              [channel_id](
                  const std::shared_ptr<MessageT>& message,
                  const transport::MessageInfo&,
                  const config::RoleAttributes&) {
                (void)data::DataDispatcher<MessageT>::Instance()
                    ->Dispatch(channel_id, message);
              });
      if (receiver == nullptr) {
        StopTask(task);
        return Fail();
      }

      channel_manager =
          discovery::TopologyManager::Instance()->channel_manager();
      if (!channel_manager->Join(role_attr_, config::ROLE_READER)) {
        StopTask(task);
        return Fail();
      }

      receiver->Enable();
      {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        visitor_ = std::move(visitor);
        task_ = task;
        receiver_ = std::move(receiver);
        channel_manager_ = std::move(channel_manager);
        initialized_.store(true, std::memory_order_release);
        initializing_ = false;
      }
      return true;
    } catch (...) {
      StopTask(task);
      return Fail();
    }
  }

  void Shutdown() override {
    ReceiverPtr receiver;
    VisitorPtr visitor;
    scheduler::TaskHandle task;
    std::shared_ptr<discovery::ChannelManager> channel_manager;

    {
      std::lock_guard<std::mutex> lock(lifecycle_mutex_);
      if (!initialized_.exchange(false, std::memory_order_acq_rel)) {
        return;
      }
      receiver = std::move(receiver_);
      visitor = std::move(visitor_);
      task = task_;
      task_ = {};
      channel_manager = std::move(channel_manager_);
    }

    // 先停止接收新消息，再停止协程，最后移除拓扑。
    if (receiver != nullptr) {
      receiver->Disable();
    }
    StopTask(task);
    visitor.reset();
    if (channel_manager != nullptr) {
      channel_manager->Leave(role_attr_, config::ROLE_READER);
    }
  }

  /**
   * @brief 手动注入消息时仍保持与接收线程相同的处理语义。
   */
  void Enqueue(const std::shared_ptr<MessageT>& message) {
    HandleMessage(message);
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
  static void StopTask(scheduler::TaskHandle& task) {
    if (!task.Valid()) {
      return;
    }
    task.RequestStop();
    if (!task.WaitFor(std::chrono::seconds(3))) {
      task.Cancel();
      (void)task.WaitFor(std::chrono::seconds(1));
    }
  }

  void HandleMessage(const std::shared_ptr<MessageT>& message) {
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
      try {
        callback_(message);
      } catch (const std::exception& error) {
        AWARN << "Subscriber callback threw exception: " << error.what();
      } catch (...) {
        AWARN << "Subscriber callback threw unknown exception";
      }
    }
  }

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
  VisitorPtr visitor_;
  scheduler::TaskHandle task_;
  std::shared_ptr<discovery::ChannelManager> channel_manager_;
  BlockerPtr blocker_;
  std::atomic<std::int64_t> latest_receive_ns_{0};
  std::atomic<std::int64_t> receive_interval_ns_{0};
};

}  // namespace cyber

#endif  // CYBER_NODE_SUBSCRIBER_H_
