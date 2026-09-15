#include "discovery/topology_bridge.h"

#include <unistd.h>

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

#include "common/global_data.h"
#include "config/role_attributes.h"
#include "config/transport_config.h"
#include "discovery/change_bus.h"
#include "proto/topology_change.pb.h"
#include "transport/transport.h"

namespace cyber {
namespace discovery {
namespace {

using message::proto::TopologyChangeProto;
using message::proto::TopologyQosProto;
using message::proto::TopologyRoleProto;

template <typename Enum>
std::uint32_t EnumValue(const Enum value) {
  return static_cast<std::uint32_t>(
      static_cast<std::underlying_type_t<Enum>>(value));
}

void FillQos(const config::QosProfile& source,
             TopologyQosProto* target) {
  target->set_history(EnumValue(source.history));
  target->set_depth(source.depth);
  target->set_mps(source.mps);
  target->set_msg_size(source.msg_size);
  target->set_reliability(EnumValue(source.reliability));
  target->set_durability(EnumValue(source.durability));
}

void FillRole(const config::RoleAttributes& source,
              TopologyRoleProto* target) {
  target->set_host_name(source.host_name);
  target->set_host_ip(source.host_ip);
  target->set_process_id(source.process_id);
  target->set_channel_name(source.channel_name);
  target->set_channel_id(source.channel_id);
  target->set_id(source.id);
  target->set_node_name(source.node_name);
  target->set_node_id(source.node_id);
  target->set_message_type(source.message_type);
  FillQos(source.qos_profile, target->mutable_qos_profile());
}

config::QosProfile ReadQos(const TopologyQosProto& source) {
  config::QosProfile qos;
  qos.history = static_cast<config::QosHistoryPolicy>(
      source.history());
  qos.depth = source.depth();
  qos.mps = source.mps();
  qos.msg_size = source.msg_size();
  qos.reliability = static_cast<config::QosReliabilityPolicy>(
      source.reliability());
  qos.durability = static_cast<config::QosDurabilityPolicy>(
      source.durability());
  return qos;
}

config::RoleAttributes ReadRole(const TopologyRoleProto& source) {
  config::RoleAttributes attr;
  attr.host_name = source.host_name();
  attr.host_ip = source.host_ip();
  attr.process_id = source.process_id();
  attr.channel_name = source.channel_name();
  attr.channel_id = source.channel_id();
  attr.id = source.id();
  attr.node_name = source.node_name();
  attr.node_id = source.node_id();
  attr.message_type = source.message_type();
  attr.qos_profile = ReadQos(source.qos_profile());
  return attr;
}

TopologyChangeProto ToProto(const config::ChangeMsg& source) {
  TopologyChangeProto target;
  target.set_timestamp(source.timestamp);
  target.set_change_type(static_cast<std::uint32_t>(
      source.change_type));
  target.set_operate_type(static_cast<std::uint32_t>(
      source.operate_type));
  target.set_role_type(static_cast<std::uint32_t>(
      source.role_type));
  FillRole(source.role_attr, target.mutable_role_attr());
  return target;
}

config::ChangeMsg FromProto(const TopologyChangeProto& source) {
  config::ChangeMsg target;
  target.timestamp = source.timestamp();
  target.change_type =
      static_cast<config::ChangeType>(source.change_type());
  target.operate_type =
      static_cast<config::OperateType>(source.operate_type());
  target.role_type =
      static_cast<config::RoleType>(source.role_type());
  target.role_attr = ReadRole(source.role_attr());
  return target;
}

config::RoleAttributes BridgeAttributes() {
  config::RoleAttributes attr;
  attr.host_name = "localhost";
  attr.process_id = static_cast<std::int32_t>(::getpid());
  attr.node_name = "__cmw_topology_bridge__";
  attr.channel_name = TopologyBridge::BroadcastChannelName();
  attr.channel_id =
      common::GlobalData::RegisterChannel(attr.channel_name);
  attr.id = common::GlobalData::GenerateHashId(
      attr.channel_name + ":" + std::to_string(::getpid()));
  attr.qos_profile.history = config::QosHistoryPolicy::kKeepLast;
  attr.qos_profile.depth = 128;
  attr.qos_profile.reliability =
      config::QosReliabilityPolicy::kReliable;
  attr.qos_profile.durability =
      config::QosDurabilityPolicy::kTransientLocal;
  return attr;
}

}  // namespace

TopologyBridge::TopologyBridge(ChangeBus& bus, RemoteCallback callback)
    : bus_(bus), callback_(std::move(callback)) {
  const auto attributes = BridgeAttributes();
  auto* factory = transport::Transport::Instance();
  transmitter_ =
      factory->CreateTransmitter<
          message::proto::TopologyChangeProto>(
          attributes, config::OptionalMode::kRtps);
  receiver_ =
      factory->CreateReceiver<
          message::proto::TopologyChangeProto>(
          attributes,
          [this](
              const std::shared_ptr<
                  message::proto::TopologyChangeProto>& message,
              const transport::MessageInfo&,
              const config::RoleAttributes&) {
            if (shutdown_.load(std::memory_order_acquire)) {
              return;
            }
            config::ChangeMsg change = FromProto(*message);
            // Fast DDS 会把本地 Writer 的消息也投递给同进程 Reader。
            // process_id 相同表示本地变更，本地表已经更新，直接跳过。
            if (change.role_attr.process_id ==
                static_cast<std::int32_t>(::getpid())) {
              return;
            }
            if (callback_) {
              callback_(change);
            }
            bus_.NotifyLocal(change);
          },
          config::OptionalMode::kRtps);
  if (receiver_ != nullptr) {
    receiver_->Enable();
  }
}

TopologyBridge::~TopologyBridge() { Shutdown(); }

void TopologyBridge::Publish(const config::ChangeMsg& message) {
  if (shutdown_.load(std::memory_order_acquire) ||
      transmitter_ == nullptr) {
    return;
  }
  (void)transmitter_->Transmit(
      std::make_shared<TopologyChangeProto>(ToProto(message)));
}

void TopologyBridge::Shutdown() {
  if (shutdown_.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  if (receiver_ != nullptr) {
    receiver_->Disable();
    receiver_.reset();
  }
  if (transmitter_ != nullptr) {
    transmitter_->Disable();
    transmitter_.reset();
  }
}

}  // namespace discovery
}  // namespace cyber
