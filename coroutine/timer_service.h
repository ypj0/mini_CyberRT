#pragma once

#ifndef CYBER_COROUTINE_TIMER_SERVICE_H_
#define CYBER_COROUTINE_TIMER_SERVICE_H_

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <utility>
#include <vector>

namespace cyber {
namespace coroutine {

/**
 * @brief 供协程定时等待使用的进程级单线程定时器。
 *
 * 一次 SleepFor 不会创建一条线程，也不会阻塞 Executor 的 worker。定时器
 * 线程只负责在到期时调用回调；回调随后通过 ResumeHandle 把恢复动作投递给
 * 真正的 Executor。
 */
class TimerService final {
 public:
  using Clock = std::chrono::steady_clock;

  static TimerService& Instance() {
    static TimerService service;
    return service;
  }

  template <typename Rep, typename Period>
  void ScheduleAfter(const std::chrono::duration<Rep, Period>& delay,
                     std::function<void()> callback) {
    const auto now = Clock::now();
    const auto duration =
        std::chrono::duration_cast<Clock::duration>(delay);
    const auto deadline =
        duration.count() > 0 ? now + duration : now;

    {
      std::lock_guard<std::mutex> lock(mutex_);
      entries_.push(Entry{deadline, sequence_++, std::move(callback)});
    }
    cv_.notify_one();
  }

 private:
  struct Entry {
    Clock::time_point deadline;
    std::uint64_t sequence;
    std::function<void()> callback;
  };

  struct LaterFirst {
    bool operator()(const Entry& lhs, const Entry& rhs) const noexcept {
      if (lhs.deadline == rhs.deadline) {
        return lhs.sequence > rhs.sequence;
      }
      return lhs.deadline > rhs.deadline;
    }
  };

  TimerService() : worker_([this] { Run(); }) {}

  ~TimerService() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopped_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
      worker_.join();
    }
  }

  void Run() {
    while (true) {
      std::function<void()> callback;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return stopped_ || !entries_.empty(); });
        if (stopped_) {
          return;
        }

        const auto deadline = entries_.top().deadline;
        if (Clock::now() < deadline) {
          // 不在这里写固定 deadline 的谓词：新插入的更早定时器也会 notify，
          // wait_until 返回后应重新检查优先队列顶部，而不是继续等到旧时间。
          cv_.wait_until(lock, deadline);
          continue;
        }

        callback = entries_.top().callback;
        entries_.pop();
      }

      if (callback) {
        callback();
      }
    }
  }

  std::mutex mutex_;
  std::condition_variable cv_;
  std::priority_queue<Entry, std::vector<Entry>, LaterFirst> entries_;
  std::uint64_t sequence_ = 0;
  bool stopped_ = false;
  std::thread worker_;
};

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_TIMER_SERVICE_H_
