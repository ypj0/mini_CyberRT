#pragma once

#ifndef CYBER_NODE_PUBLISHER_BASE_H_
#define CYBER_NODE_PUBLISHER_BASE_H_

#include <atomic>
#include <string>
#include <utility>
#include <vector>

#include "config/role_attributes.h"

namespace cyber {

class PublisherBase {
 public:
  explicit PublisherBase(config::RoleAttributes role_attr)
      : role_attr_(std::move(role_attr)) {}
  virtual ~PublisherBase() = default;

  virtual bool Init() = 0;
  virtual void Shutdown() = 0;
  virtual bool HasSubscriber() = 0;
  virtual void GetSubscribers(
      std::vector<config::RoleAttributes>* subscribers) = 0;

  const std::string& GetChannelName() const noexcept {
    return role_attr_.channel_name;
  }
  std::uint64_t ChannelId() const noexcept {
    return role_attr_.channel_id;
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

#endif  // CYBER_NODE_PUBLISHER_BASE_H_
