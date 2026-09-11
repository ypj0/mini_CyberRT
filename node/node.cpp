#include "node/node.h"

#include <memory>
#include <string>
#include <utility>

namespace cyber {

Node::Node(const std::string& node_name,
           const std::string& name_space)
    : node_name_(node_name),
      name_space_(name_space),
      impl_(std::make_unique<NodeChannelImpl>(node_name)) {}

void Node::Observe() {
  std::map<std::string, std::shared_ptr<SubscriberBase>> subscribers;
  {
    std::lock_guard<std::mutex> lock(subscribers_mutex_);
    subscribers = subscribers_;
  }
  for (const auto& [name, subscriber] : subscribers) {
    (void)name;
    subscriber->Observe();
  }
}

void Node::ClearData() {
  std::map<std::string, std::shared_ptr<SubscriberBase>> subscribers;
  {
    std::lock_guard<std::mutex> lock(subscribers_mutex_);
    subscribers = subscribers_;
  }
  for (const auto& [name, subscriber] : subscribers) {
    (void)name;
    subscriber->ClearData();
  }
}

std::unique_ptr<Node> CreateNode(const std::string& node_name,
                                 const std::string& name_space) {
  if (node_name.empty()) {
    return nullptr;
  }
  return std::unique_ptr<Node>(
      new Node(node_name, name_space));
}

}  // namespace cyber
