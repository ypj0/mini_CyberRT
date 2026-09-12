#pragma once

#ifndef CYBER_DISCOVERY_TOPOLOGY_MANAGER_H_
#define CYBER_DISCOVERY_TOPOLOGY_MANAGER_H_

#include <atomic>
#include <memory>
#include <mutex>
#include <new>

#include "discovery/change_bus.h"
#include "discovery/specific_manager/channel_manager.h"
#include "discovery/specific_manager/node_manager.h"

namespace cyber {
namespace discovery {

/**
 * @brief 当前进程的拓扑管理器。
 *
 * NodeManager 和 ChannelManager 共享同一个 ChangeBus。任一侧产生 Join/Leave
 * 后，TopologyManager、ChannelManager 和 NodeManager 的监听者都能收到事件。
 *
 * CMW 通过 Fast DDS 将 ChangeMsg 广播给其他进程。当前使用进程内 ChangeBus，
 * 保留拓扑查询和监听接口，不依赖 DDS Participant。
 */
class TopologyManager {
 public:
  using ChangeFunc = ChangeBus::ChangeFunc;
  using ChangeConnection = ChangeBus::Connection;

  ~TopologyManager() = default;

  static TopologyManager* Instance(bool create_if_needed = true) {
    static std::atomic<TopologyManager*> instance{nullptr};
    static std::once_flag once;
    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }
    std::call_once(once, [] {
      instance.store(new (std::nothrow) TopologyManager(),
                     std::memory_order_release);
    });
    return instance.load(std::memory_order_acquire);
  }

  static void CleanUp() noexcept {}

  ChangeConnection AddChangeListener(const ChangeFunc& callback) {
    return bus_->AddListener(callback);
  }

  void RemoveChangeListener(const ChangeConnection connection) {
    bus_->RemoveListener(connection);
  }

  const std::shared_ptr<NodeManager>& node_manager() const noexcept {
    return node_manager_;
  }

  const std::shared_ptr<ChannelManager>& channel_manager() const noexcept {
    return channel_manager_;
  }

  void Shutdown() {
    bus_->Clear();
    node_manager_->Reset();
    channel_manager_->Reset();
  }

 private:
  TopologyManager()
      : bus_(std::make_shared<ChangeBus>()),
        node_manager_(std::make_shared<NodeManager>(bus_)),
        channel_manager_(std::make_shared<ChannelManager>(bus_)) {}

  TopologyManager(const TopologyManager&) = delete;
  TopologyManager& operator=(const TopologyManager&) = delete;

  std::shared_ptr<ChangeBus> bus_;
  std::shared_ptr<NodeManager> node_manager_;
  std::shared_ptr<ChannelManager> channel_manager_;
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_TOPOLOGY_MANAGER_H_
