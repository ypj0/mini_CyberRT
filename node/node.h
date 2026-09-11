#pragma once

#ifndef CYBER_NODE_NODE_H_
#define CYBER_NODE_NODE_H_

#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "node/node_channel_impl.h"

namespace cyber {

class Node {
 public:
  ~Node() = default;

  const std::string& Name() const noexcept { return node_name_; }

  template <typename MessageT>
  std::shared_ptr<Publisher<MessageT>> CreatePublisher(
      const config::RoleAttributes& role_attr) {
    return impl_->CreatePublisher<MessageT>(role_attr);
  }

  template <typename MessageT>
  std::shared_ptr<Publisher<MessageT>> CreatePublisher(
      const std::string& channel_name) {
    return impl_->CreatePublisher<MessageT>(channel_name);
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriber(
      const config::RoleAttributes& role_attr,
      const CallbackFunc<MessageT>& callback = nullptr) {
    return CreateSubscriberInternal<MessageT>(
        role_attr.channel_name,
        [&] {
          return impl_->CreateSubscriber<MessageT>(
              role_attr, callback);
        });
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriber(
      const std::string& channel_name,
      const CallbackFunc<MessageT>& callback = nullptr) {
    return CreateSubscriberInternal<MessageT>(
        channel_name,
        [&] {
          return impl_->CreateSubscriber<MessageT>(
              channel_name, callback);
        });
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriber(
      const SubscriberConfig& config,
      const CallbackFunc<MessageT>& callback = nullptr) {
    return CreateSubscriberInternal<MessageT>(
        config.channel_name,
        [&] {
          return impl_->CreateSubscriber<MessageT>(
              config, callback);
        });
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> GetSubscriber(
      const std::string& channel_name) {
    std::lock_guard<std::mutex> lock(subscribers_mutex_);
    auto it = subscribers_.find(channel_name);
    if (it == subscribers_.end()) {
      return nullptr;
    }
    return std::dynamic_pointer_cast<Subscriber<MessageT>>(it->second);
  }

  void Observe();
  void ClearData();

 private:
  friend std::unique_ptr<Node> CreateNode(
      const std::string&, const std::string&);

  explicit Node(const std::string& node_name,
                const std::string& name_space = "");

  template <typename MessageT, typename Create>
  std::shared_ptr<Subscriber<MessageT>> CreateSubscriberInternal(
      const std::string& channel_name, Create&& create) {
    std::lock_guard<std::mutex> lock(subscribers_mutex_);
    if (channel_name.empty() ||
        subscribers_.find(channel_name) != subscribers_.end()) {
      return nullptr;
    }

    auto subscriber = create();
    if (subscriber != nullptr) {
      subscribers_.emplace(channel_name, subscriber);
    }
    return subscriber;
  }

  std::string node_name_;
  std::string name_space_;
  std::unique_ptr<NodeChannelImpl> impl_;
  std::mutex subscribers_mutex_;
  std::map<std::string, std::shared_ptr<SubscriberBase>> subscribers_;
};

std::unique_ptr<Node> CreateNode(
    const std::string& node_name,
    const std::string& name_space = "");

}  // namespace cyber

#endif  // CYBER_NODE_NODE_H_
