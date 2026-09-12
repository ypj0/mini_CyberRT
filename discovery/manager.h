#pragma once

#ifndef CYBER_DISCOVERY_MANAGER_H_
#define CYBER_DISCOVERY_MANAGER_H_

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "config/topology_change.h"
#include "discovery/change_bus.h"

namespace cyber {
namespace discovery {

/**
 * @brief NodeManager 和 ChannelManager 的公共监听与通知基类。
 */
class Manager {
 public:
  using ChangeFunc = std::function<void(const config::ChangeMsg&)>;
  using ChangeConnection = std::uint64_t;

  explicit Manager(std::shared_ptr<ChangeBus> global_bus = nullptr)
      : global_bus_(std::move(global_bus)) {}
  virtual ~Manager() = default;

  ChangeConnection AddChangeListener(const ChangeFunc& callback) {
    if (!callback) {
      return 0;
    }
    std::lock_guard<std::mutex> lock(listener_mutex_);
    const ChangeConnection id = next_connection_++;
    listeners_.emplace(id, callback);
    return id;
  }

  void RemoveChangeListener(const ChangeConnection connection) {
    if (connection == 0) {
      return;
    }
    std::lock_guard<std::mutex> lock(listener_mutex_);
    listeners_.erase(connection);
  }

 protected:
  void Broadcast(const config::RoleAttributes& attr,
                 const config::RoleType role,
                 const config::OperateType operation) {
    config::ChangeMsg message;
    message.timestamp = static_cast<std::uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    message.change_type =
        role == config::ROLE_NODE
            ? config::CHANGE_NODE
            : config::CHANGE_CHANNEL;
    message.operate_type = operation;
    message.role_type = role;
    message.role_attr = attr;

    std::vector<ChangeFunc> callbacks;
    {
      std::lock_guard<std::mutex> lock(listener_mutex_);
      callbacks.reserve(listeners_.size());
      for (const auto& [id, callback] : listeners_) {
        (void)id;
        callbacks.emplace_back(callback);
      }
    }

    for (const auto& callback : callbacks) {
      callback(message);
    }
    if (global_bus_ != nullptr) {
      global_bus_->Notify(message);
    }
  }

 private:
  std::mutex listener_mutex_;
  ChangeConnection next_connection_ = 1;
  std::unordered_map<ChangeConnection, ChangeFunc> listeners_;
  std::shared_ptr<ChangeBus> global_bus_;
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_MANAGER_H_
