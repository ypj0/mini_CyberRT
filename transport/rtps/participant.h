#pragma once

#ifndef CYBER_TRANSPORT_RTPS_PARTICIPANT_H_
#define CYBER_TRANSPORT_RTPS_PARTICIPANT_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include <fastrtps/rtps/participant/RTPSParticipant.h>

namespace cyber {
namespace transport {
namespace rtps {

/**
 * @brief 一个进程共享的 Fast DDS RTPSParticipant。
 *
 * 同一进程中的所有 RTPS Writer 和 Reader 复用一个 Participant，与 CMW 的
 * Participant 抽象保持一致。真正创建延迟到第一个 RTPS 端点需要它时。
 */
class Participant {
 public:
  explicit Participant(std::string name);
  ~Participant();

  Participant(const Participant&) = delete;
  Participant& operator=(const Participant&) = delete;

  eprosima::fastrtps::rtps::RTPSParticipant* Get();
  void Shutdown();
  bool IsShutdown() const noexcept {
    return shutdown_.load(std::memory_order_acquire);
  }

 private:
  bool Create();

  const std::string name_;
  std::atomic<bool> shutdown_{false};
  std::mutex mutex_;
  eprosima::fastrtps::rtps::RTPSParticipant* participant_ = nullptr;
};

using ParticipantPtr = std::shared_ptr<Participant>;

}  // namespace rtps
}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_RTPS_PARTICIPANT_H_
