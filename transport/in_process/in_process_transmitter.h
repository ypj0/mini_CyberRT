#pragma once

#ifndef CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_TRANSMITTER_H_
#define CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_TRANSMITTER_H_

#include <atomic>
#include <memory>

#include "transport/in_process/in_process_bus.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

template <typename MessageT>
class InProcessTransmitter final : public Transmitter<MessageT> {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;

  explicit InProcessTransmitter(
      const config::RoleAttributes& attr)
      : Transmitter<MessageT>(attr) {}

  void Enable() override { enabled_.store(true, std::memory_order_release); }
  void Disable() override { enabled_.store(false, std::memory_order_release); }

  bool Transmit(const MessagePtr& message,
                const MessageInfo& message_info) override {
    if (!enabled_.load(std::memory_order_acquire) ||
        message == nullptr) {
      return false;
    }

    MessageInfo info = message_info;
    info.set_sender_id(this->id());
    return InProcessBus<MessageT>::Instance().Dispatch(
        this->attr_.channel_id, message, info);
  }

 private:
  std::atomic<bool> enabled_{true};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_IN_PROCESS_IN_PROCESS_TRANSMITTER_H_
