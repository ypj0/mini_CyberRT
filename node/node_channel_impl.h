#pragma once

#ifndef CYBER_NODE_NODE_CHANNEL_IMPL_H_
#define CYBER_NODE_NODE_CHANNEL_IMPL_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "common/global_data.h"
#include "config/role_attributes.h"
#include "discovery/topology_manager.h"
#include "message/message_traits.h"
#include "node/publisher.h"
#include "node/subscriber.h"

namespace cyber {

struct SubscriberConfig {
  SubscriberConfig() {
    qos_profile.history =
        config::QosHistoryPolicy::kKeepLast;
    qos_profile.depth = 1;
    qos_profile.mps = 0;
    qos_profile.reliability =
        config::QosReliabilityPolicy::kReliable;
    qos_profile.durability =
        config::QosDurabilityPolicy::kVolatile;
    pending_queue_size = 1;
  }

  std::string channel_name;
  config::QosProfile qos_profile;
  std::uint32_t pending_queue_size = 1;
};

class Node;

class NodeChannelImpl {
 public:
  explicit NodeChannelImpl(std::string node_name)
      : node_name_(std::move(node_name)) {
    auto* global = common::GlobalData::Instance();
    node_attr_.host_name = global->HostName();
    node_attr_.host_ip = global->HostIp();
    node_attr_.process_id = global->ProcessId();
    node_attr_.node_name = node_name_;
    node_attr_.node_id =
        common::GlobalData::RegisterNode(node_name_);
    node_manager_ =
        discovery::TopologyManager::Instance()->node_manager();
    node_joined_ =
        node_manager_->Join(node_attr_, config::ROLE_NODE);
  }

  ~NodeChannelImpl() {
    if (node_joined_ && node_manager_ != nullptr) {
      node_manager_->Leave(node_attr_, config::ROLE_NODE);
    }
  }

  const std::string& NodeName() const noexcept { return node_name_; }

  template <typename MessageT>
  std::shared_ptr<Publisher<MessageT>> CreatePublisher(
      const config::RoleAttributes& role_attr) {
    if (role_attr.channel_name.empty()) {
      return nullptr;
    }

    config::RoleAttributes attr = role_attr;
    FillInAttr<MessageT>(&attr);
    auto publisher = std::make_shared<Publisher<MessageT>>(attr);
    return publisher->Init() ? publisher : nullptr;
  }

  template <typename MessageT>
  std::shared_ptr<Publisher<MessageT>> CreatePublisher(
      const std::string& channel_name) {
    config::RoleAttributes attr;
    attr.channel_name = channel_name;
    return CreatePublisher<MessageT>(attr);
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriber(
      const config::RoleAttributes& role_attr,
      const CallbackFunc<MessageT>& callback = nullptr,
      const std::uint32_t pending_queue_size =
          kDefaultPendingQueueSize) {
    if (role_attr.channel_name.empty()) {
      return nullptr;
    }

    config::RoleAttributes attr = role_attr;
    FillInAttr<MessageT>(&attr);
    auto subscriber = std::make_shared<Subscriber<MessageT>>(
        attr, callback, pending_queue_size);
    return subscriber->Init() ? subscriber : nullptr;
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriber(
      const std::string& channel_name,
      const CallbackFunc<MessageT>& callback = nullptr) {
    config::RoleAttributes attr;
    attr.channel_name = channel_name;
    return CreateSubscriber<MessageT>(attr, callback);
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriber(
      const SubscriberConfig& config,
      const CallbackFunc<MessageT>& callback = nullptr) {
    config::RoleAttributes attr;
    attr.channel_name = config.channel_name;
    attr.qos_profile = config.qos_profile;
    return CreateSubscriber<MessageT>(
        attr, callback, config.pending_queue_size);
  }

 private:
  template <typename MessageT>
  void FillInAttr(config::RoleAttributes* attr) {
    attr->host_name = node_attr_.host_name;
    attr->host_ip = node_attr_.host_ip;
    attr->process_id = node_attr_.process_id;
    attr->node_name = node_attr_.node_name;
    attr->node_id = node_attr_.node_id;
    attr->channel_id =
        common::GlobalData::RegisterChannel(attr->channel_name);
    attr->message_type = message::MessageType<MessageT>();
    attr->id = common::GlobalData::GenerateHashId(
        attr->node_name + ":" + attr->channel_name + ":" +
        attr->message_type + ":" +
        std::to_string(endpoint_counter_.fetch_add(
            1, std::memory_order_relaxed)));
  }

  std::string node_name_;
  config::RoleAttributes node_attr_;
  std::atomic<std::uint64_t> endpoint_counter_{1};
  std::shared_ptr<discovery::NodeManager> node_manager_;
  bool node_joined_ = false;
};

}  // namespace cyber

#endif  // CYBER_NODE_NODE_CHANNEL_IMPL_H_
