#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <mutex>
#include <thread>

#include "base/macros.h"

namespace cyber {
namespace base {

/**
 * @brief 队列或线程池在暂时无法继续操作时使用的等待策略接口。
 *
 * 接口保持与原 CyberRT 实现一致：
 * - EmptyWait() 执行一次等待。
 * - NotifyOne() 通知等待者状态可能发生变化。
 * - BreakAllWait() 要求所有等待者退出。
 *
 * 这三种接口不携带“队列由空变非空”或“队列由满变非满”的方向信息，因此
 * 条件变量策略只能采用兼容性广播。新代码若需要严格区分生产和消费方向，可以在
 * 队列层分别持有两个 WaitStrategy 实例，而不需要修改本接口。
 */
class WaitStrategy {
 public:
  virtual ~WaitStrategy() = default;

  /**
   * @brief 兼容原接口的单次通知。
   *
   * 自旋、让出和睡眠策略不需要通知，因此默认实现为空。
   */
  virtual void NotifyOne() {}

  /**
   * @brief 通知所有等待者退出。
   *
   * 非阻塞策略会立即检查退出标志，因此默认实现为空。
   */
  virtual void BreakAllWait() {}

  /**
   * @brief 等待一次状态变化。
   *
   * @return true 表示调用方应重新检查队列状态；false 表示超时或收到退出请求。
   */
  virtual bool EmptyWait() = 0;
};

namespace detail {

/**
 * @brief 条件变量阻塞策略的内部等待状态。
 *
 * 原实现直接调用 cv_.wait(lock)。如果状态变化和通知发生在调用方检查失败之后、
 * 当前线程真正进入 wait 之前，通知会丢失。本实现先记录待消费通知数量：
 *
 * - NotifyOne() 在锁内增加通知计数，再广播唤醒等待者。
 * - EmptyWait() 若发现已有待消费通知，会立即返回，不进入睡眠。
 * - 等待使用谓词，自动处理条件变量伪唤醒。
 *
 * 由于原接口没有“非空/非满”方向，通知采用 notify_all 让所有等待者重新检查。
 * 这不能区分生产者与消费者，但可以避免 notify_one 只唤醒错误方向后长期停滞。
 */
class BlockingWaitState {
 public:
  void Notify() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (break_requested_) {
        return;
      }
      pending_notifications_ += 1;
    }
    cv_.notify_all();
  }

  void Break() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      break_requested_ = true;
      pending_notifications_ = 0;
    }
    cv_.notify_all();
  }

  bool Wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    if (break_requested_) {
      return false;
    }

    if (pending_notifications_ == 0) {
      cv_.wait(lock, [this] {
        return break_requested_ || pending_notifications_ > 0;
      });
    }

    if (break_requested_) {
      return false;
    }

    pending_notifications_ -= 1;
    return true;
  }

  bool WaitFor(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (break_requested_) {
      return false;
    }

    if (pending_notifications_ == 0) {
      const bool signaled = cv_.wait_for(lock, timeout, [this] {
        return break_requested_ || pending_notifications_ > 0;
      });
      if (!signaled || break_requested_) {
        return false;
      }
    }

    pending_notifications_ -= 1;
    return true;
  }

 private:
  std::mutex mutex_;
  std::condition_variable cv_;
  std::uint64_t pending_notifications_ = 0;
  bool break_requested_ = false;
};

}  // namespace detail

/**
 * @brief 使用条件变量阻塞等待。
 *
 * 等待期间不占用 CPU，适合较长时间等待。为了修复原实现的 lost wakeup，通知
 * 会计数，等待使用谓词；为了兼容不携带方向的旧接口，NotifyOne 会广播唤醒。
 */
class BlockWaitStrategy : public WaitStrategy {
 public:
  void NotifyOne() override { state_.Notify(); }

  bool EmptyWait() override { return state_.Wait(); }

  void BreakAllWait() override { state_.Break(); }

 private:
  detail::BlockingWaitState state_;
};

/**
 * @brief 定期睡眠后重新检查状态。
 *
 * 默认睡眠 10ms。该策略不需要 NotifyOne，适合对延迟要求不高的低频轮询。
 * 睡眠时间保存在原子变量中，允许运行期间安全修改。
 */
class SleepWaitStrategy : public WaitStrategy {
 public:
  SleepWaitStrategy() = default;

  explicit SleepWaitStrategy(std::uint64_t sleep_time_us)
      : sleep_time_us_(sleep_time_us) {}

  bool EmptyWait() override {
    std::this_thread::sleep_for(
        std::chrono::microseconds(
            sleep_time_us_.load(std::memory_order_relaxed)));
    return !break_requested_.load(std::memory_order_acquire);
  }

  void BreakAllWait() override {
    break_requested_.store(true, std::memory_order_release);
  }

  void SetSleepTimeMicroSeconds(std::uint64_t sleep_time_us) {
    sleep_time_us_.store(sleep_time_us, std::memory_order_relaxed);
  }

 private:
  std::atomic<std::uint64_t> sleep_time_us_{10000};
  std::atomic<bool> break_requested_{false};
};

/**
 * @brief 每次失败后让出操作系统调度机会。
 *
 * 适合短时间等待。若线程数远大于 CPU 核心数，频繁 yield 仍可能带来较高调度
 * 开销，此时应改用阻塞策略。
 */
class YieldWaitStrategy : public WaitStrategy {
 public:
  bool EmptyWait() override {
    if (break_requested_.load(std::memory_order_acquire)) {
      return false;
    }
    std::this_thread::yield();
    return !break_requested_.load(std::memory_order_acquire);
  }

  void BreakAllWait() override {
    break_requested_.store(true, std::memory_order_release);
  }

 private:
  std::atomic<bool> break_requested_{false};
};

/**
 * @brief 忙等策略。
 *
 * 每次等待只执行 CPU 自旋提示，立即返回并重新检查队列。延迟最低，但会持续
 * 占用 CPU，只适用于等待极短且线程拥有足够 CPU 资源的场景。
 */
class BusySpinWaitStrategy : public WaitStrategy {
 public:
  bool EmptyWait() override {
    if (break_requested_.load(std::memory_order_acquire)) {
      return false;
    }
    ::cpu_relax();
    return !break_requested_.load(std::memory_order_acquire);
  }

  void BreakAllWait() override {
    break_requested_.store(true, std::memory_order_release);
  }

 private:
  std::atomic<bool> break_requested_{false};
};

/**
 * @brief 带超时的条件变量等待。
 *
 * 在阻塞策略基础上增加最大等待时间。超时或 BreakAllWait 时 EmptyWait 返回
 * false，调用方应退出等待循环。
 */
class TimeoutBlockWaitStrategy : public WaitStrategy {
 public:
  TimeoutBlockWaitStrategy() = default;

  explicit TimeoutBlockWaitStrategy(std::uint64_t timeout_ms)
      : timeout_ms_(ClampTimeout(timeout_ms)) {}

  void NotifyOne() override { state_.Notify(); }

  bool EmptyWait() override {
    return state_.WaitFor(std::chrono::milliseconds(
        timeout_ms_.load(std::memory_order_relaxed)));
  }

  void BreakAllWait() override { state_.Break(); }

  void SetTimeout(std::uint64_t timeout_ms) {
    timeout_ms_.store(ClampTimeout(timeout_ms), std::memory_order_relaxed);
  }

 private:
  static std::int64_t ClampTimeout(std::uint64_t timeout_ms) {
    constexpr auto kMax =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    return timeout_ms > kMax ? std::numeric_limits<std::int64_t>::max()
                             : static_cast<std::int64_t>(timeout_ms);
  }

  detail::BlockingWaitState state_;
  std::atomic<std::int64_t> timeout_ms_{0};
};

}  // namespace base
}  // namespace cyber
