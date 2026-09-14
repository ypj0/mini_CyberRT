#pragma once

#ifndef CYBER_TRANSPORT_RECEIVER_RTPS_RECEIVER_H_
#define CYBER_TRANSPORT_RECEIVER_RTPS_RECEIVER_H_

#include <atomic>
#include <memory>
#include <utility>

#include "transport/dispatcher/rtps_dispatcher.h"
#include "transport/receiver/receiver.h"

namespace cyber {
namespace transport {

/**
 * @brief 把 Transport Receiver 注册到进程级 RtpsDispatcher。
 *
 * 同一 Channel 和消息类型的多个 Receiver 共享一份底层 RTPS Reader；
 * Dispatcher 收到字节后为每个 Receiver 独立反序列化，再调用其回调。
 */
template <typename MessageT>
class RtpsReceiver final : public Receiver<MessageT> {
 public:
  using Base = Receiver<MessageT>;

  RtpsReceiver(const config::RoleAttributes& attr,
               typename Base::MessageListener listener)
      : Base(attr, std::move(listener)),
        dispatcher_(RtpsDispatcher::Instance()) {}

  ~RtpsReceiver() override { Disable(); }

  void Enable() override {
    if (enabled_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    dispatcher_->AddListener<MessageT>(
        this->attr_,
        [this](const std::shared_ptr<MessageT>& message,
               const MessageInfo& info,
               const config::RoleAttributes& attr) {
          this->OnNewMessage(message, info);
          (void)attr;
        });
  }

  void Disable() override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    dispatcher_->RemoveListener<MessageT>(this->attr_);
  }

  void Enable(const config::RoleAttributes&) override { Enable(); }
  void Disable(const config::RoleAttributes&) override { Disable(); }

 private:
  RtpsDispatcher* dispatcher_ = nullptr;
  std::atomic<bool> enabled_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_RECEIVER_RTPS_RECEIVER_H_
