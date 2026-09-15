#pragma once

#ifndef CYBER_DISCOVERY_NODE_MANAGER_H_
#define CYBER_DISCOVERY_NODE_MANAGER_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "discovery/manager.h"

namespace cyber {
namespace discovery {

/**
 * @brief 维护当前进程拓扑中的 Node 注册表。
 */
class NodeManager final : public Manager {
 public:
  using RoleAttrVec = std::vector<config::RoleAttributes>;

  explicit NodeManager(std::shared_ptr<ChangeBus> bus = nullptr)
      : Manager(std::move(bus)) {}

  bool Join(const config::RoleAttributes& attr,
            const config::RoleType role = config::ROLE_NODE) {
    if (role != config::ROLE_NODE || attr.node_name.empty() ||
        attr.node_id == 0) {
      return false;
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (nodes_.find(attr.node_id) == nodes_.end()) {
        nodes_.emplace(attr.node_id, attr);
      } else {
        return false;
      }
    }
    Broadcast(attr, config::ROLE_NODE, config::OPT_JOIN);
    return true;
  }

  bool Leave(const config::RoleAttributes& attr,
             const config::RoleType role = config::ROLE_NODE) {
    if (role != config::ROLE_NODE || attr.node_id == 0) {
      return false;
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto it = nodes_.find(attr.node_id);
      if (it == nodes_.end()) {
        return false;
      }
      nodes_.erase(it);
    }
    Broadcast(attr, config::ROLE_NODE, config::OPT_LEAVE);
    return true;
  }

  bool HasNode(const std::string& node_name) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, attr] : nodes_) {
      (void)id;
      if (attr.node_name == node_name) {
        return true;
      }
    }
    return false;
  }

  void GetNodes(RoleAttrVec* nodes) const {
    if (nodes == nullptr) {
      return;
    }
    nodes->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    nodes->reserve(nodes_.size());
    for (const auto& [id, attr] : nodes_) {
      (void)id;
      nodes->emplace_back(attr);
    }
  }

  /**
   * @brief 应用远端 ChangeMsg，不再次广播。
   *
   * 返回 true 表示本地表实际发生变化并应通知本地监听者。
   */
  bool ApplyRemote(const config::RoleAttributes& attr,
                   const config::RoleType role,
                   const config::OperateType operation) {
    if (role != config::ROLE_NODE || attr.node_name.empty() ||
        attr.node_id == 0) {
      return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (operation == config::OPT_JOIN) {
      return nodes_.emplace(attr.node_id, attr).second;
    }
    if (operation == config::OPT_LEAVE) {
      return nodes_.erase(attr.node_id) != 0;
    }
    return false;
  }

  void Reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    nodes_.clear();
  }

 private:
  mutable std::mutex mutex_;
  std::unordered_map<std::uint64_t, config::RoleAttributes> nodes_;
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_NODE_MANAGER_H_
