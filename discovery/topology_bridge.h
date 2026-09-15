#pragma once

#ifndef CYBER_DISCOVERY_TOPOLOGY_BRIDGE_H_
#define CYBER_DISCOVERY_TOPOLOGY_BRIDGE_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "config/topology_change.h"
#include "transport/receiver/receiver.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace message {
namespace proto {
class TopologyChangeProto;
}
}  // namespace message

namespace discovery {

class ChangeBus;

/**
 * @brief 用 Fast DDS RTPS 把一个进程的 ChangeMsg 广播给其他进程。
 *
 * 消息采用 Protobuf，而不是 CMW 的自定义 DataStream。Bridge 只负责序列化
 * 和网络收发；本地拓扑更新仍由 NodeManager/ChannelManager 完成。
 */
class TopologyBridge {
 public:
  using RemoteCallback =
      std::function<void(const config::ChangeMsg&)>;

  TopologyBridge(ChangeBus& bus, RemoteCallback callback);
  ~TopologyBridge();

  TopologyBridge(const TopologyBridge&) = delete;
  TopologyBridge& operator=(const TopologyBridge&) = delete;

  void Publish(const config::ChangeMsg& message);
  void Shutdown();

  static std::string BroadcastChannelName() {
    return "__cmw_topology_change__";
  }

 private:
  ChangeBus& bus_;
  RemoteCallback callback_;
  std::shared_ptr<transport::Transmitter<
      message::proto::TopologyChangeProto>>
      transmitter_;
  std::shared_ptr<transport::Receiver<
      message::proto::TopologyChangeProto>>
      receiver_;
  std::atomic<bool> shutdown_{false};
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_TOPOLOGY_BRIDGE_H_
