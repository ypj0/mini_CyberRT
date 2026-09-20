#pragma once

#ifndef CYBER_TRANSPORT_TRANSMITTER_TRANSMITTER_H_
#define CYBER_TRANSPORT_TRANSMITTER_TRANSMITTER_H_

#include <atomic>
#include <memory>
#include <utility>

#include "event/perf_event_cache.h"
#include "transport/common/endpoint.h"
#include "transport/message/message_info.h"

namespace cyber {
namespace transport {

/**
 * @brief CMW 风格发送端基类。
 *
 * Transport 后端只实现 Transmit(message, message_info)，基类负责维护单调
 * 递增的消息序号，避免每种后端重复处理。
 */
template <typename MessageT>
class Transmitter : public Endpoint {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;

  explicit Transmitter(const config::RoleAttributes& attr)
      : Endpoint(attr) {}
  ~Transmitter() override = default;

  virtual void Enable() {}
  virtual void Disable() {}
  virtual void Enable(const config::RoleAttributes&) { Enable(); }
  virtual void Disable(const config::RoleAttributes&) { Disable(); }

  virtual bool Transmit(const MessagePtr& message) {
    if (message == nullptr) {
      return false;
    }
    MessageInfo info;
    info.set_sender_id(id_);
    info.set_seq_num(NextSeqNum());
    // CMW 在传输入口记录 TRANSMIT_BEGIN。事件缓存默认关闭；启用后队列满也
    // 只是丢弃采样事件，不反向阻塞实际消息发送。
    event::PerfEventCache::Instance()->AddTransportEvent(
        event::TransPerf::TRANSMIT_BEGIN,
        attr_.channel_id, info.seq_num());
    return Transmit(message, info);
  }

  virtual bool Transmit(const MessagePtr& message,
                        const MessageInfo& message_info) = 0;

 protected:
  std::uint64_t NextSeqNum() noexcept {
    return seq_num_.fetch_add(1, std::memory_order_relaxed) + 1U;
  }

 private:
  std::atomic<std::uint64_t> seq_num_{0};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_TRANSMITTER_TRANSMITTER_H_
