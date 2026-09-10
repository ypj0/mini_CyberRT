#pragma once

#ifndef CYBER_TRANSPORT_RECEIVER_RECEIVER_H_
#define CYBER_TRANSPORT_RECEIVER_RECEIVER_H_

#include <functional>
#include <memory>
#include <utility>

#include "transport/common/endpoint.h"
#include "transport/message/message_info.h"

namespace cyber {
namespace transport {

template <typename MessageT>
class InProcessBus;

template <typename MessageT>
class Receiver
    : public Endpoint,
      public std::enable_shared_from_this<Receiver<MessageT>> {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;
  using MessageListener = std::function<void(
      const MessagePtr&, const MessageInfo&,
      const config::RoleAttributes&)>;

  Receiver(const config::RoleAttributes& attr,
           MessageListener listener)
      : Endpoint(attr), message_listener_(std::move(listener)) {}
  ~Receiver() override = default;

  virtual void Enable() = 0;
  virtual void Disable() = 0;
  virtual void Enable(const config::RoleAttributes& opposite_attr) = 0;
  virtual void Disable(const config::RoleAttributes& opposite_attr) = 0;

 protected:
  friend class InProcessBus<MessageT>;

  void OnNewMessage(const MessagePtr& message,
                    const MessageInfo& message_info) {
    if (message_listener_) {
      message_listener_(message, message_info, attr_);
    }
  }

 private:
  MessageListener message_listener_;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_RECEIVER_RECEIVER_H_
