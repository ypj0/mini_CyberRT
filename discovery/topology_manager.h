#pragma once

#ifndef CYBER_DISCOVERY_TOPOLOGY_MANAGER_H_
#define CYBER_DISCOVERY_TOPOLOGY_MANAGER_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>

#include "discovery/change_bus.h"
#include "discovery/specific_manager/channel_manager.h"
#include "discovery/specific_manager/node_manager.h"
#include "discovery/topology_bridge.h"
#include "transport/transport.h"

namespace cyber {
namespace discovery {

/**
 * @brief 当前进程的拓扑管理器。
 *
 * NodeManager 和 ChannelManager 共享同一个 ChangeBus。任一侧产生 Join/Leave
 * 后，TopologyManager、ChannelManager 和 NodeManager 的监听者都能收到事件。
 *
 * 本地变化先更新 Manager，再由 ChangeBus 调用 TopologyBridge 发送 Fast DDS
 * RTPS。远端消息进入 NodeManager/ChannelManager 的 ApplyRemote，不再回播。
 */
class TopologyManager {
 public:
  using ChangeFunc = ChangeBus::ChangeFunc;
  using ChangeConnection = ChangeBus::Connection;

  ~TopologyManager() { Shutdown(); }

  static TopologyManager* Instance(bool create_if_needed = true) {
    static std::atomic<TopologyManager*> instance{nullptr};
    static std::once_flag once;
    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }
    std::call_once(once, [] {
      // 保证 Transport 比 TopologyManager 先构造、后析构，远端桥接端点
      // 总能在 Participant 仍然有效时停止。
      transport::Transport::Instance();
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
    if (shutdown_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    bus_->SetRemotePublisher({});
    if (bridge_ != nullptr) {
      bridge_->Shutdown();
    }
    bus_->Clear();
    node_manager_->Reset();
    channel_manager_->Reset();
  }

 private:
  TopologyManager()
      : bus_(std::make_shared<ChangeBus>()),
        node_manager_(std::make_shared<NodeManager>(bus_)),
        channel_manager_(std::make_shared<ChannelManager>(bus_)),
        bridge_(std::make_unique<TopologyBridge>(
            *bus_, [this](const config::ChangeMsg& message) {
              ApplyRemote(message);
            })) {
    bus_->SetRemotePublisher(
        [this](const config::ChangeMsg& message) {
          if (bridge_ != nullptr) {
            bridge_->Publish(message);
          }
        });
  }

  TopologyManager(const TopologyManager&) = delete;
  TopologyManager& operator=(const TopologyManager&) = delete;

  void ApplyRemote(const config::ChangeMsg& message) {
    const bool changed =
        message.role_type == config::ROLE_NODE
            ? node_manager_->ApplyRemote(
                  message.role_attr, message.role_type,
                  message.operate_type)
            : channel_manager_->ApplyRemote(
                  message.role_attr, message.role_type,
                  message.operate_type);
    (void)changed;
  }

  std::atomic<bool> shutdown_{false};
  std::shared_ptr<ChangeBus> bus_;
  std::shared_ptr<NodeManager> node_manager_;
  std::shared_ptr<ChannelManager> channel_manager_;
  std::unique_ptr<TopologyBridge> bridge_;
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_TOPOLOGY_MANAGER_H_
