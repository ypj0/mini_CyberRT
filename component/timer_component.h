#pragma once

#ifndef CYBER_COMPONENT_TIMER_COMPONENT_H_
#define CYBER_COMPONENT_TIMER_COMPONENT_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

#include "component/component_base.h"

namespace cyber {

/**
 * @brief 按固定周期调用 Proc 的组件。
 *
 * interval 单位为毫秒，与 CyberRT 的 TimerComponentConfig 语义一致。定时
 * 线程只负责驱动 Proc，业务回调本身可以访问组件 protected 成员。
 */
class TimerComponent : public ComponentBase {
 public:
  TimerComponent() = default;
  ~TimerComponent() override { Shutdown(); }

  bool Initialize(
      const config::TimerComponentConfig& config) override;

  bool Process();
  std::uint64_t GetInterval() const noexcept { return interval_ms_; }

 protected:
  void Clear() override;

 private:
  virtual bool Proc() = 0;
  void RunTimer();

  std::uint64_t interval_ms_ = 0;
  std::atomic<bool> stop_timer_{false};
  std::mutex timer_mutex_;
  std::condition_variable timer_cv_;
  std::thread timer_thread_;
};

}  // namespace cyber

#endif  // CYBER_COMPONENT_TIMER_COMPONENT_H_
