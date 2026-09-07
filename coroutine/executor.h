#pragma once

#ifndef CYBER_COROUTINE_EXECUTOR_H_
#define CYBER_COROUTINE_EXECUTOR_H_

#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace cyber {
namespace coroutine {

/**
 * @brief 协程恢复动作的执行器接口。
 *
 * Executor 只接收一个可执行函数，不关心它内部恢复的是哪个协程。正常实现应
 * 尽快返回，不应在接收任务时长时间阻塞数据通知线程。
 */
class Executor {
 public:
  virtual ~Executor() = default;
  virtual void Post(std::function<void()> task) = 0;
};

/**
 * @brief 手动执行器。
 *
 * Post 只把任务放进队列，RunOne/RunAll 由测试线程显式调用。它用来构造
 * 可重复的协程恢复顺序，不会在 Post 内部同步恢复当前协程。
 */
class ManualExecutor final : public Executor {
 public:
  void Post(std::function<void()> task) override {
    std::lock_guard<std::mutex> lock(mutex_);
    tasks_.emplace_back(std::move(task));
  }

  bool RunOne() {
    std::function<void()> task;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (tasks_.empty()) {
        return false;
      }
      task = std::move(tasks_.front());
      tasks_.pop_front();
    }
    task();
    return true;
  }

  std::size_t RunAll() {
    std::size_t count = 0;
    while (RunOne()) {
      ++count;
    }
    return count;
  }

  std::size_t Pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return tasks_.size();
  }

 private:
  mutable std::mutex mutex_;
  std::deque<std::function<void()>> tasks_;
};

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_EXECUTOR_H_
