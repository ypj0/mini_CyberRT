#pragma once

#ifndef CYBER_NODE_PUBLISHER_H_
#define CYBER_NODE_PUBLISHER_H_

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "node/publisher_base.h"
#include "discovery/topology_manager.h"
#include "transport/transport.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {

/**
 * @brief CMW 风格发布端。
 *
 * Publisher 只负责把业务消息交给 Transmitter。Channel 路由、接收者管理和
 * 通信方式在后端实现，因此切换到真正的 DDS/SHM 后不需要改变发布端接口。
 */
template <typename MessageT>
class Publisher final : public PublisherBase {
 public:
  using TransmitterPtr =
      std::shared_ptr<transport::Transmitter<MessageT>>;

  explicit Publisher(config::RoleAttributes role_attr)
      : PublisherBase(std::move(role_attr)) {}

  ~Publisher() override { Shutdown(); }

  bool Init() override {
    TransmitterPtr transmitter;
    std::shared_ptr<discovery::ChannelManager> channel_manager;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (initialized_.load(std::memory_order_acquire)) {
        return true;
      }
      if (initializing_) {
        return false;
      }
      initializing_ = true;

      transmitter =
          transport::Transport::Instance()->CreateTransmitter<MessageT>(
              role_attr_);
      if (transmitter == nullptr) {
        initializing_ = false;
        return false;
      }

      role_attr_.id = transmitter->id().HashValue();
      transmitter->Enable();
      channel_manager =
          discovery::TopologyManager::Instance()->channel_manager();
    }

    if (!channel_manager->Join(role_attr_,
                               config::ROLE_WRITER)) {
      transmitter->Disable();
      std::lock_guard<std::mutex> lock(mutex_);
      initializing_ = false;
      return false;
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      transmitter_ = std::move(transmitter);
      channel_manager_ = std::move(channel_manager);
      initializing_ = false;
      initialized_.store(true, std::memory_order_release);
    }
    return true;
  }

  void Shutdown() override {
    TransmitterPtr transmitter;
    std::shared_ptr<discovery::ChannelManager> channel_manager;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!initialized_.exchange(false, std::memory_order_acq_rel)) {
        return;
      }
      transmitter = std::move(transmitter_);
      channel_manager = std::move(channel_manager_);
    }
    transmitter->Disable();
    if (channel_manager != nullptr) {
      channel_manager->Leave(role_attr_, config::ROLE_WRITER);
    }
  }

  bool Publish(const MessageT& message) {
    return Publish(std::make_shared<MessageT>(message));
  }

  bool Publish(const std::shared_ptr<MessageT>& message) {
    TransmitterPtr transmitter;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!initialized_.load(std::memory_order_acquire) ||
          transmitter_ == nullptr) {
        return false;
      }
      transmitter = transmitter_;
    }
    return transmitter->Transmit(message);
  }

  bool HasSubscriber() override {
    auto manager = ChannelManagerSnapshot();
    return manager != nullptr &&
           manager->HasReader(role_attr_.channel_name);
  }

  void GetSubscribers(
      std::vector<config::RoleAttributes>* subscribers) override {
    if (subscribers == nullptr) {
      return;
    }
    auto manager = ChannelManagerSnapshot();
    if (manager == nullptr) {
      subscribers->clear();
      return;
    }
    manager->GetReadersOfChannel(role_attr_.channel_name, subscribers);
  }

 private:
  std::shared_ptr<discovery::ChannelManager>
  ChannelManagerSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return channel_manager_;
  }

  mutable std::mutex mutex_;
  bool initializing_ = false;
  TransmitterPtr transmitter_;
  std::shared_ptr<discovery::ChannelManager> channel_manager_;
};

}  // namespace cyber

#endif  // CYBER_NODE_PUBLISHER_H_
