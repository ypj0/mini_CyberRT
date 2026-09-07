#pragma once

#ifndef CYBER_SCHEDULER_SCHEDULER_H_
#define CYBER_SCHEDULER_SCHEDULER_H_

#include <atomic>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "coroutine/executor.h"
#include "coroutine/task.h"
#include "coroutine/task_context.h"
#include "coroutine/task_runner.h"

namespace cyber {
namespace scheduler {

/**
 * @brief 创建长期协程任务后返回给调用者的操作句柄。
 *
 * Scheduler 的任务表会在任务结束后自动移除条目，但 TaskHandle 仍持有
 * TaskRunner，因此调用者仍能等待结束、读取异常或执行取消。
 *
 * Handle 可以复制。它不拥有 Scheduler 对象，也不会重新启动任务。
 */
class TaskHandle {
 public:
  TaskHandle() = default;

  std::uint64_t id() const noexcept { return id_; }
  bool Valid() const noexcept { return runner_ != nullptr; }

  bool Done() const { return runner_ != nullptr && runner_->Done(); }
  bool Cancelled() const {
    return runner_ != nullptr && runner_->Cancelled();
  }
  std::exception_ptr Exception() const {
    return runner_ == nullptr ? nullptr : runner_->Exception();
  }

  std::shared_ptr<coroutine::TaskContext> Context() const {
    return context_;
  }

  bool RequestStop() const noexcept {
    return context_ != nullptr && context_->RequestStop();
  }

  bool StopRequested() const noexcept {
    return context_ != nullptr && context_->StopRequested();
  }

  /**
   * @brief 请求强制取消任务。
   *
   * Cancel 只负责发信号；WaitFor 或 Done 用于确认协程已经不会继续访问
   * 业务对象。若任务当前正在另一个线程执行，Done 在本次 Resume 返回后才
   * 会变成 true。
   */
  void Cancel() const noexcept {
    if (runner_ != nullptr) {
      runner_->Cancel();
    }
    if (context_ != nullptr) {
      context_->RequestStop();
    }
  }

  template <typename Rep, typename Period>
  bool WaitFor(const std::chrono::duration<Rep, Period>& timeout) const {
    return runner_ != nullptr && runner_->WaitFor(timeout);
  }

 private:
  friend class Scheduler;

  TaskHandle(std::uint64_t id,
             std::shared_ptr<coroutine::TaskContext> context,
             std::shared_ptr<coroutine::TaskRunner<void>> runner)
      : id_(id),
        context_(std::move(context)),
        runner_(std::move(runner)) {}

  std::uint64_t id_ = 0;
  std::shared_ptr<coroutine::TaskContext> context_;
  std::shared_ptr<coroutine::TaskRunner<void>> runner_;
};

/**
 * @brief 长时间运行协程任务的生命周期管理器。
 *
 * Scheduler 不实现线程本身，恢复动作仍由 Executor 决定在哪条线程执行。
 * 它负责：
 * - 为任务创建 TaskContext；
 * - 创建并启动 TaskRunner；
 * - 保存任务名称、ID、停止上下文和 runner；
 * - 任务结束后自动从活动任务表移除；
 * - 统一请求停止或强制取消。
 */
class Scheduler {
 public:
  struct TaskInfo {
    std::uint64_t id = 0;
    std::string name;
    bool stop_requested = false;
    bool done = false;
    bool cancelled = false;
    bool has_exception = false;
  };

  explicit Scheduler(coroutine::Executor& executor) : executor_(executor) {}

  Scheduler(const Scheduler&) = delete;
  Scheduler& operator=(const Scheduler&) = delete;

  /**
   * @brief 析构时停止并取消所有仍受管理的任务。
   *
   * Executor 必须长于 Scheduler。已经被投递但尚未执行的恢复闭包可能仍持有
   * TaskRunner；它们在 Executor 上看到 Cancel 状态后不会再访问业务对象。
   */
  ~Scheduler() { CancelAll(); }

  /**
   * @brief 通过工厂创建任务，由 Scheduler 提供 TaskContext。
   *
   * 工厂在 Scheduler 调用线程上执行，只负责返回 lazy Task，协程体不会在此时
   * 运行。任务启动后才通过 TaskContext 检查停止状态。
   */
  template <typename Factory>
    requires std::invocable<
                 Factory&, std::shared_ptr<coroutine::TaskContext>>
  TaskHandle CreateTask(std::string name, Factory&& factory) {
    auto context = std::make_shared<coroutine::TaskContext>();
    auto task = std::invoke(
        std::forward<Factory>(factory), context);
    return RegisterTask(std::move(name), std::move(task),
                        std::move(context));
  }

  /**
   * @brief 直接注册一个已经创建的 Task。
   *
   * 调用者可以传入自己的 TaskContext；不传时由 Scheduler 创建。
   */
  TaskHandle CreateTask(
      std::string name, coroutine::Task<void> task,
      std::shared_ptr<coroutine::TaskContext> context = nullptr) {
    if (context == nullptr) {
      context = std::make_shared<coroutine::TaskContext>();
    }
    return RegisterTask(std::move(name), std::move(task),
                        std::move(context));
  }

  /**
   * @brief 请求指定任务协作停止。
   *
   * 返回 false 表示任务已经结束并被自动移除。重复 Stop 仍然返回 true；
   * 具体是否第一次触发由 TaskContext::RequestStop 判断。
   */
  bool StopTask(const std::uint64_t id) {
    std::shared_ptr<coroutine::TaskContext> context;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      auto it = state_->tasks.find(id);
      if (it == state_->tasks.end()) {
        return false;
      }
      context = it->second.context;
    }
    context->RequestStop();
    return true;
  }

  /**
   * @brief 强制取消任务并立即从活动任务表移除。
   */
  bool CancelTask(const std::uint64_t id) {
    Entry entry;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      auto it = state_->tasks.find(id);
      if (it == state_->tasks.end()) {
        return false;
      }
      entry = std::move(it->second);
      state_->tasks.erase(it);
    }

    entry.runner->Cancel();
    entry.context->RequestStop();
    return true;
  }

  /**
   * @brief 请求所有活动任务协作停止，返回收到请求的任务数。
   */
  std::size_t StopAll() {
    std::vector<std::shared_ptr<coroutine::TaskContext>> contexts;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      contexts.reserve(state_->tasks.size());
      for (const auto& [id, entry] : state_->tasks) {
        (void)id;
        contexts.emplace_back(entry.context);
      }
    }

    for (const auto& context : contexts) {
      context->RequestStop();
    }
    return contexts.size();
  }

  /**
   * @brief 强制取消所有任务并清空活动任务表。
   */
  std::size_t CancelAll() {
    std::vector<Entry> entries;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      entries.reserve(state_->tasks.size());
      for (auto& [id, entry] : state_->tasks) {
        (void)id;
        entries.emplace_back(std::move(entry));
      }
      state_->tasks.clear();
    }

    for (const auto& entry : entries) {
      entry.runner->Cancel();
    }
    for (const auto& entry : entries) {
      entry.context->RequestStop();
    }
    return entries.size();
  }

  std::size_t TaskCount() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->tasks.size();
  }

  std::optional<TaskInfo> FindTask(const std::uint64_t id) const {
    Entry entry;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      auto it = state_->tasks.find(id);
      if (it == state_->tasks.end()) {
        return std::nullopt;
      }
      entry = it->second;
    }

    TaskInfo info;
    info.id = id;
    info.name = entry.name;
    info.stop_requested = entry.context->StopRequested();
    info.done = entry.runner->Done();
    info.cancelled = entry.runner->Cancelled();
    info.has_exception = entry.runner->Exception() != nullptr;
    return info;
  }

  template <typename Rep, typename Period>
  bool WaitForTask(
      const std::uint64_t id,
      const std::chrono::duration<Rep, Period>& timeout) const {
    std::shared_ptr<coroutine::TaskRunner<void>> runner;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      auto it = state_->tasks.find(id);
      if (it == state_->tasks.end()) {
        return false;
      }
      runner = it->second.runner;
    }
    return runner->WaitFor(timeout);
  }

  template <typename Rep, typename Period>
  bool WaitForAll(
      const std::chrono::duration<Rep, Period>& timeout) const {
    std::vector<std::shared_ptr<coroutine::TaskRunner<void>>> runners;
    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      runners.reserve(state_->tasks.size());
      for (const auto& [id, entry] : state_->tasks) {
        (void)id;
        runners.emplace_back(entry.runner);
      }
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for (const auto& runner : runners) {
      const auto now = std::chrono::steady_clock::now();
      if (now >= deadline || !runner->WaitFor(deadline - now)) {
        return false;
      }
    }
    return true;
  }

 private:
  struct Entry {
    std::string name;
    std::shared_ptr<coroutine::TaskContext> context;
    std::shared_ptr<coroutine::TaskRunner<void>> runner;
  };

  struct State {
    mutable std::mutex mutex;
    std::unordered_map<std::uint64_t, Entry> tasks;
  };

  std::uint64_t NextId() noexcept {
    std::uint64_t id = next_id_.fetch_add(1, std::memory_order_relaxed);
    if (id == 0) {
      id = next_id_.fetch_add(1, std::memory_order_relaxed);
    }
    return id;
  }

  TaskHandle RegisterTask(
      std::string name, coroutine::Task<void> task,
      std::shared_ptr<coroutine::TaskContext> context) {
    const std::uint64_t id = NextId();
    const std::weak_ptr<State> weak_state = state_;

    auto runner = coroutine::TaskRunner<void>::Create(
        std::move(task), executor_, [weak_state, id] {
          if (auto state = weak_state.lock()) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->tasks.erase(id);
          }
        });

    {
      std::lock_guard<std::mutex> lock(state_->mutex);
      state_->tasks.emplace(
          id, Entry{std::move(name), context, runner});
    }

    runner->Start();
    return TaskHandle(id, std::move(context), std::move(runner));
  }

  coroutine::Executor& executor_;
  std::atomic<std::uint64_t> next_id_{1};
  std::shared_ptr<State> state_ = std::make_shared<State>();
};

}  // namespace scheduler
}  // namespace cyber

#endif  // CYBER_SCHEDULER_SCHEDULER_H_
