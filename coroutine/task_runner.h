#pragma once

#ifndef CYBER_COROUTINE_TASK_RUNNER_H_
#define CYBER_COROUTINE_TASK_RUNNER_H_

#include <chrono>
#include <condition_variable>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>

#include "coroutine/executor.h"
#include "coroutine/resume_handle.h"
#include "coroutine/task.h"

namespace cyber {
namespace coroutine {

/**
 * @brief 根 Task 的拥有者、生命周期凭据和线程安全恢复入口。
 *
 * Task 本身不知道应该在哪条线程恢复。TaskRunner 把当前实际挂起的
 * coroutine_handle 交给 Executor，并用 scheduled/pending 状态保证同一任务
 * 不会在两个线程上同时 Resume。
 *
 * TaskRunner 可以先 Create、由上层放入任务表，再调用 Start。完成回调在
 * 任务正常完成或被取消后执行，用于让任务表自动清理已经结束的任务。
 */
template <typename T>
class TaskRunner final
    : public detail::ResumeHandle,
      public std::enable_shared_from_this<TaskRunner<T>> {
 public:
  using CompletionCallback = std::function<void()>;

  TaskRunner(const TaskRunner&) = delete;
  TaskRunner& operator=(const TaskRunner&) = delete;

  /**
   * @brief 创建尚未启动的 Root Task。
   *
   * 该方法不投递首次恢复，调用者可以在 Start 前完成注册或其他初始化。
   */
  static std::shared_ptr<TaskRunner<T>> Create(
      Task<T> task, Executor& executor,
      CompletionCallback completion_callback = {}) {
    auto runner = std::shared_ptr<TaskRunner<T>>(
        new TaskRunner<T>(std::move(task), executor,
                          std::move(completion_callback)));
    runner->task_.SetResumeHandle(runner);
    return runner;
  }

  /**
   * @brief 首次向 Executor 投递根协程恢复。
   *
   * Start 只能生效一次；任务已经完成或取消时不会再次投递。
   */
  void Start() {
    bool should_post = false;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (started_ || done_) {
        return;
      }
      started_ = true;
      scheduled_ = true;
      should_post = true;
    }

    if (should_post) {
      PostResume(task_.GetHandle());
    }
  }

  /**
   * @brief 恢复实际挂起的协程句柄。
   *
   * 根 Task co_await 子 Task 后，当前挂起的可能是子协程，因此这里必须接收
   * await_suspend 得到的 coroutine_handle，而不能总恢复根 Task 的句柄。
   *
   * 如果已有恢复任务在排队或正在执行，本次请求只记录 pending。当前恢复
   * 返回后，如果协程尚未结束，会再投递 pending 句柄。
   */
  void ScheduleResume(std::coroutine_handle<> handle) override {
    if (!handle || handle.done()) {
      return;
    }

    bool should_post = false;
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (done_ || !started_) {
        return;
      }
      if (scheduled_) {
        pending_handle_ = handle;
        return;
      }
      scheduled_ = true;
      pending_handle_ = nullptr;
      should_post = true;
    }

    if (should_post) {
      PostResume(handle);
    }
  }

  /**
   * @brief 强制取消任务。
   *
   * 如果任务当前没有运行，会立即销毁协程帧；如果另一个线程正在 Resume，
   * 则先标记 done，等待本次 Resume 返回后再销毁帧，避免 use-after-free。
   */
  void Cancel() noexcept {
    CompletionCallback callback;
    bool reset_now = false;

    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (done_) {
        return;
      }
      cancelled_ = true;
      pending_handle_ = nullptr;
      reset_now = !running_;
      if (reset_now) {
        done_ = true;
        callback = std::move(completion_callback_);
        finished_cv_.notify_all();
      }
    }

    if (reset_now) {
      task_.Reset();
    }
    InvokeCompletion(std::move(callback));
  }

  bool Done() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return done_;
  }

  bool Cancelled() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return cancelled_;
  }

  std::exception_ptr Exception() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return exception_;
  }

  /**
   * @brief 等待任务结束。
   *
   * 不能在任务自己的执行线程上调用，否则 executor 无法安排剩余 worker 完成
   * 该任务。超时返回 false。
   */
  template <typename Rep, typename Period>
  bool WaitFor(const std::chrono::duration<Rep, Period>& timeout) const {
    std::unique_lock<std::mutex> lock(state_mutex_);
    return finished_cv_.wait_for(lock, timeout, [this] { return done_; });
  }

 private:
  TaskRunner(Task<T> task, Executor& executor,
             CompletionCallback completion_callback)
      : task_(std::move(task)),
        executor_(executor),
        completion_callback_(std::move(completion_callback)) {}

  void PostResume(std::coroutine_handle<> handle) {
    auto self = this->shared_from_this();
    executor_.Post(
        [self, handle] { self->RunScheduled(handle); });
  }

  void RunScheduled(std::coroutine_handle<> handle) {
    bool completed = false;
    bool repost = false;
    bool reset_after_resume = false;
    std::coroutine_handle<> repost_handle;
    std::exception_ptr unexpected_exception;
    CompletionCallback callback;

    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      if (done_) {
        scheduled_ = false;
        return;
      }
      running_ = true;
    }

    try {
      if (handle && !handle.done()) {
        handle.resume();
      }
      completed = task_.Done();
    } catch (...) {
      // 正常业务异常由 promise_type::unhandled_exception 保存。这里只处理
      // await_suspend 等协程基础设施本身意外抛出的异常。
      unexpected_exception = std::current_exception();
      completed = true;
    }

    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      running_ = false;
      scheduled_ = false;

      if (cancelled_) {
        // Cancel 在 Resume 期间只设置了 cancelled。现在协程已经离开运行状态，
        // 可以安全销毁仍处于挂起状态的协程帧。
        done_ = true;
        pending_handle_ = nullptr;
        reset_after_resume = true;
        callback = std::move(completion_callback_);
        finished_cv_.notify_all();
      } else if (completed) {
        done_ = true;
        exception_ = unexpected_exception != nullptr
                         ? unexpected_exception
                         : task_.Exception();
        pending_handle_ = nullptr;
        callback = std::move(completion_callback_);
        finished_cv_.notify_all();
      } else if (pending_handle_) {
        repost_handle = pending_handle_;
        pending_handle_ = nullptr;
        scheduled_ = true;
        repost = true;
      }
    }

    if (reset_after_resume) {
      task_.Reset();
    }
    InvokeCompletion(std::move(callback));

    if (repost) {
      PostResume(repost_handle);
    }
  }

  static void InvokeCompletion(CompletionCallback callback) noexcept {
    if (!callback) {
      return;
    }
    try {
      callback();
    } catch (...) {
      // 完成回调属于任务表清理逻辑，不能破坏时间轮或工作线程。
    }
  }

  Task<T> task_;
  Executor& executor_;
  CompletionCallback completion_callback_;

  mutable std::mutex state_mutex_;
  mutable std::condition_variable finished_cv_;
  bool started_ = false;
  bool scheduled_ = false;
  bool running_ = false;
  bool done_ = false;
  bool cancelled_ = false;
  std::coroutine_handle<> pending_handle_ = nullptr;
  std::exception_ptr exception_;
};

/**
 * @brief 创建根 Task 并立即启动。
 *
 * 返回的 runner 同时是任务生命周期凭据。调用者可以等待它、提前释放以取消，
 * 或把 shared_ptr 存进更上层的任务表。
 */
template <typename T>
std::shared_ptr<TaskRunner<T>> RunTask(
    Task<T> task, Executor& executor,
    typename TaskRunner<T>::CompletionCallback completion_callback = {}) {
  auto runner = TaskRunner<T>::Create(
      std::move(task), executor, std::move(completion_callback));
  runner->Start();
  return runner;
}

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_TASK_RUNNER_H_
