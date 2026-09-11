#pragma once

#ifndef CYBER_NODE_SUBSCRIBER_BASE_H_
#define CYBER_NODE_SUBSCRIBER_BASE_H_

#include <atomic>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "config/role_attributes.h"

namespace cyber {

class SubscriberBase {
 public:
  explicit SubscriberBase(config::RoleAttributes role_attr)
      : role_attr_(std::move(role_attr)) {}
  virtual ~SubscriberBase() = default;

  virtual bool Init() = 0;
  virtual void Shutdown() = 0;
  virtual void ClearData() = 0;
  virtual void Observe() = 0;
  virtual bool Empty() const = 0;
  virtual bool HasReceived() const = 0;
  virtual double GetDelaySec() const = 0;
  virtual std::uint32_t PendingQueueSize() const = 0;
  virtual bool HasPublisher() const { return false; }
  virtual void GetPublishers(
      std::vector<config::RoleAttributes>* publishers) const {
    if (publishers != nullptr) {
      publishers->clear();
    }
  }

  const std::string& GetChannelName() const noexcept {
    return role_attr_.channel_name;
  }
  std::uint64_t ChannelId() const noexcept {
    return role_attr_.channel_id;
  }
  const config::QosProfile& GetQosProfile() const noexcept {
    return role_attr_.qos_profile;
  }
  const config::RoleAttributes& GetRoleAttributes() const noexcept {
    return role_attr_;
  }
  bool IsInit() const noexcept {
    return initialized_.load(std::memory_order_acquire);
  }

 protected:
  config::RoleAttributes role_attr_;
  std::atomic<bool> initialized_{false};
};

}  // namespace cyber

#endif  // CYBER_NODE_SUBSCRIBER_BASE_H_
