#pragma once

#ifndef CYBER_NODE_PUBLISHER_H_
#define CYBER_NODE_PUBLISHER_H_

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "node/publisher_base.h"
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
    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_.load(std::memory_order_acquire)) {
      return true;
    }

    transmitter_ =
        transport::Transport::Instance()->CreateTransmitter<MessageT>(
            role_attr_);
    if (transmitter_ == nullptr) {
      return false;
    }

    role_attr_.id = transmitter_->id().HashValue();
    transmitter_->Enable();
    initialized_.store(true, std::memory_order_release);
    return true;
  }

  void Shutdown() override {
    TransmitterPtr transmitter;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!initialized_.exchange(false, std::memory_order_acq_rel)) {
        return;
      }
      transmitter = std::move(transmitter_);
    }
    transmitter->Disable();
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

  // 拓扑模块接入前保留 CMW 接口。当前只能确认通信后端是否仍有接收者，
  // 无法提供完整 RoleAttributes 列表。
  bool HasSubscriber() override { return false; }
  void GetSubscribers(
      std::vector<config::RoleAttributes>* subscribers) override {
    if (subscribers != nullptr) {
      subscribers->clear();
    }
  }

 private:
  std::mutex mutex_;
  TransmitterPtr transmitter_;
};

}  // namespace cyber

#endif  // CYBER_NODE_PUBLISHER_H_
