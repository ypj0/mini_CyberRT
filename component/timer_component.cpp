#include "component/timer_component.h"

#include <chrono>
#include <exception>
#include <mutex>
#include <string>

#include "common/log.h"

namespace cyber {

bool TimerComponent::Initialize(
    const config::TimerComponentConfig& config) {
  if (config.interval == 0 ||
      !PrepareComponent(config.name, config)) {
    return false;
  }

  interval_ms_ = config.interval;
  stop_timer_.store(false, std::memory_order_release);
  try {
    timer_thread_ = std::thread([this] { RunTimer(); });
  } catch (...) {
    Shutdown();
    return false;
  }
  return true;
}

bool TimerComponent::Process() {
  if (is_shutdown()) {
    return true;
  }
  return Proc();
}

void TimerComponent::Clear() {
  {
    std::lock_guard<std::mutex> lock(timer_mutex_);
    stop_timer_.store(true, std::memory_order_release);
  }
  timer_cv_.notify_all();
  if (timer_thread_.joinable()) {
    timer_thread_.join();
  }
}

void TimerComponent::RunTimer() {
  std::unique_lock<std::mutex> lock(timer_mutex_);
  while (!stop_timer_.load(std::memory_order_acquire)) {
    if (timer_cv_.wait_for(
            lock, std::chrono::milliseconds(interval_ms_),
            [this] {
              return stop_timer_.load(std::memory_order_acquire);
            })) {
      break;
    }

    lock.unlock();
    try {
      (void)Process();
    } catch (const std::exception& error) {
      AWARN << "TimerComponent Proc threw exception: " << error.what();
    } catch (...) {
      AWARN << "TimerComponent Proc threw unknown exception";
    }
    lock.lock();
  }
}

}  // namespace cyber
