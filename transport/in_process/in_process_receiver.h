#pragma once

#ifndef CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_RECEIVER_H_
#define CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_RECEIVER_H_

#include <atomic>
#include <memory>

#include "transport/in_process/in_process_bus.h"
#include "transport/receiver/receiver.h"

namespace cyber {
namespace transport {

template <typename MessageT>
class InProcessReceiver final : public Receiver<MessageT> {
 public:
  using Base = Receiver<MessageT>;

  InProcessReceiver(
      const config::RoleAttributes& attr,
      typename Base::MessageListener listener)
      : Base(attr, std::move(listener)) {}

  void Enable() override {
    if (enabled_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    InProcessBus<MessageT>::Instance().AddReceiver(
        this->attr_.channel_id, this->shared_from_this());
  }

  void Disable() override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    InProcessBus<MessageT>::Instance().RemoveReceiver(
        this->attr_.channel_id, this->shared_from_this());
  }

  void Enable(const config::RoleAttributes&) override { Enable(); }
  void Disable(const config::RoleAttributes&) override { Disable(); }

 private:
  std::atomic<bool> enabled_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_RECEIVER_H_
