#pragma once

#ifndef CYBER_DISCOVERY_CHANGE_BUS_H_
#define CYBER_DISCOVERY_CHANGE_BUS_H_

#include <cstdint>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "config/topology_change.h"

namespace cyber {
namespace discovery {

/**
 * @brief 线程安全的拓扑变更监听表。
 *
 * Notify 在锁内复制回调，在锁外执行。监听回调可以安全地添加或删除其他
 * listener，并查询刚刚完成更新的拓扑表。
 */
class ChangeBus {
 public:
  using ChangeFunc = std::function<void(const config::ChangeMsg&)>;
  using Connection = std::uint64_t;

  Connection AddListener(const ChangeFunc& callback) {
    if (!callback) {
      return 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const Connection id = next_id_++;
    listeners_.emplace(id, callback);
    return id;
  }

  void RemoveListener(const Connection connection) {
    if (connection == 0) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.erase(connection);
  }

  void Notify(const config::ChangeMsg& message) const {
    std::vector<ChangeFunc> callbacks;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      callbacks.reserve(listeners_.size());
      for (const auto& [id, callback] : listeners_) {
        (void)id;
        callbacks.emplace_back(callback);
      }
    }
    for (const auto& callback : callbacks) {
      callback(message);
    }
  }

  void Clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    listeners_.clear();
  }

 private:
  mutable std::mutex mutex_;
  Connection next_id_ = 1;
  std::unordered_map<Connection, ChangeFunc> listeners_;
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_CHANGE_BUS_H_
