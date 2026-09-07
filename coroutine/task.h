#pragma once

#ifndef CYBER_COROUTINE_TASK_H_
#define CYBER_COROUTINE_TASK_H_

#include <concepts>
#include <coroutine>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

#include "coroutine/resume_handle.h"

namespace cyber {
namespace coroutine {

template <typename T>
class Task;

template <typename T>
class TaskRunner;

namespace detail {

/**
 * @brief 管理协程帧的生命周期。
 *
 * Task 是 lazy coroutine：创建后停在 initial_suspend，第一次 Resume 才执行。
 * 协程帧只允许由 Task 当前的唯一所有者销毁。Task 本身不可复制，因此不会
 * 出现两个对象重复 destroy 同一句柄。
 */
struct TaskFrame {
  explicit TaskFrame(std::coroutine_handle<> value) : handle(value) {}

  TaskFrame(const TaskFrame&) = delete;
  TaskFrame& operator=(const TaskFrame&) = delete;

  ~TaskFrame() {
    if (handle) {
      handle.destroy();
    }
  }

  std::coroutine_handle<> handle;
};

/**
 * @brief Task<T> 和 Task<void> 共用的 promise 状态。
 *
 * continuation 保存“谁在等待这个 Task”。内层 Task 到 final_suspend 时，
 * 通过对称转移交还执行权，不额外经过线程池。
 *
 * resume_handle 指向当前根任务的 TaskRunner。根 Task co_await 内层 Task 时，
 * 这个弱引用会传给内层 promise，使内层在 DATA_WAIT 等位置仍能把恢复动作
 * 投递回同一个调度器。
 */
class TaskPromiseBase {
 public:
  std::suspend_always initial_suspend() const noexcept { return {}; }

  void unhandled_exception() noexcept {
    exception_ = std::current_exception();
  }

  std::weak_ptr<ResumeHandle> GetResumeHandle() const noexcept {
    return resume_handle_;
  }

  void SetResumeHandle(
      const std::weak_ptr<ResumeHandle>& resume_handle) noexcept {
    resume_handle_ = resume_handle;
  }

  std::exception_ptr exception() const noexcept { return exception_; }

  void RethrowIfException() const {
    if (exception_) {
      std::rethrow_exception(exception_);
    }
  }

  void SetContinuation(std::coroutine_handle<> continuation) noexcept {
    continuation_ = continuation;
  }

  std::coroutine_handle<> TakeContinuation() noexcept {
    auto continuation = continuation_;
    continuation_ = std::noop_coroutine();
    return continuation;
  }

 protected:
  std::weak_ptr<ResumeHandle> resume_handle_;
  std::coroutine_handle<> continuation_ = std::noop_coroutine();
  std::exception_ptr exception_;
};

struct TaskFinalAwaiter {
  bool await_ready() const noexcept { return false; }

  template <typename Promise>
  std::coroutine_handle<> await_suspend(
      std::coroutine_handle<Promise> handle) const noexcept {
    return handle.promise().TakeContinuation();
  }

  void await_resume() const noexcept {}
};

template <typename T>
class TaskPromise final : public TaskPromiseBase {
 public:
  Task<T> get_return_object();

  template <typename U>
    requires std::constructible_from<T, U&&>
  void return_value(U&& value) {
    value_.emplace(std::forward<U>(value));
  }

  TaskFinalAwaiter final_suspend() const noexcept { return {}; }

  T TakeResult() {
    RethrowIfException();
    if (!value_) {
      throw std::logic_error("Coroutine completed without a result");
    }
    return std::move(*value_);
  }

 private:
  std::optional<T> value_;
};

}  // namespace detail

/**
 * @brief 单次执行、懒启动、可 co_await 的栈无关 Task。
 *
 * Task 不是线程安全的并发容器。协程在任一时刻只能被一个执行者恢复；需要
 * 放到线程池、数据通知或定时器上恢复时，使用 TaskRunner 统一串行化投递。
 */
template <typename T>
class Task {
  static_assert(!std::is_reference_v<T>,
                "Task<T> does not own reference results");

 public:
  using promise_type = detail::TaskPromise<T>;
  using Handle = std::coroutine_handle<promise_type>;

  /**
   * @brief Task 在 co_await 表达式中的 awaiter。
   *
   * 外层协程关于“由谁恢复根任务”的弱引用会传给内层 promise。内层完成时
   * 通过 final_suspend 对称转移到外层，不需要额外调度。
   */
  class Awaiter {
   public:
    explicit Awaiter(Handle handle) noexcept : handle_(handle) {}

    bool await_ready() const noexcept { return handle_.done(); }

    template <typename ParentPromise>
    std::coroutine_handle<> await_suspend(
        std::coroutine_handle<ParentPromise> awaiting) noexcept {
      if constexpr (requires {
                      awaiting.promise().GetResumeHandle();
                    }) {
        handle_.promise().SetResumeHandle(
            awaiting.promise().GetResumeHandle());
      }
      handle_.promise().SetContinuation(awaiting);
      return handle_;
    }

    T await_resume() { return handle_.promise().TakeResult(); }

   private:
    Handle handle_;
  };

  Task(const Task&) = delete;
  Task& operator=(const Task&) = delete;

  Task(Task&& other) noexcept = default;
  Task& operator=(Task&& other) noexcept = default;
  ~Task() = default;

  bool Done() const noexcept {
    if (!frame_) {
      return true;
    }
    return Handle::from_address(frame_->handle.address()).done();
  }

  /**
   * @brief 恢复一次，直到下一次挂起或运行结束。
   *
   * 调用者必须保证同一 Task 不会从多个线程同时 Resume。普通的 co_await
   * 使用对称转移；根任务使用 TaskRunner 串行投递。
   */
  void Resume() {
    if (!frame_) {
      return;
    }
    Handle handle = Handle::from_address(frame_->handle.address());
    if (!handle.done()) {
      handle.resume();
    }
  }

  /**
   * @brief 放弃尚未完成的协程并销毁协程帧。
   *
   * TaskRunner 会在确认没有线程正在 Resume 时调用该接口。直接调用方必须
   * 自行保证当前没有协程正在运行。
   */
  void Reset() noexcept { frame_.reset(); }

  Awaiter operator co_await() & noexcept { return Awaiter{GetHandle()}; }
  Awaiter operator co_await() && noexcept { return Awaiter{GetHandle()}; }

  /**
   * @brief 取出已经完成的结果。
   *
   * 结果只能取出一次。正常调度路径不会直接调用该接口，SyncWait 和上层
   * 任务读取结果时使用。
   */
  T TakeResult() {
    if (!Done()) {
      throw std::logic_error("Task result requested before completion");
    }
    return Promise().TakeResult();
  }

 private:
  friend class TaskRunner<T>;
  friend class detail::TaskPromise<T>;

  explicit Task(std::unique_ptr<detail::TaskFrame> frame)
      : frame_(std::move(frame)) {}

  Handle GetHandle() const noexcept {
    return Handle::from_address(frame_->handle.address());
  }

  promise_type& Promise() noexcept { return GetHandle().promise(); }
  const promise_type& Promise() const noexcept {
    return GetHandle().promise();
  }

  void SetResumeHandle(
      const std::weak_ptr<detail::ResumeHandle>& resume_handle) noexcept {
    Promise().SetResumeHandle(resume_handle);
  }

  std::exception_ptr Exception() const noexcept {
    return Promise().exception();
  }

  std::unique_ptr<detail::TaskFrame> frame_;
};

template <typename T>
Task<T> detail::TaskPromise<T>::get_return_object() {
  using Handle = std::coroutine_handle<detail::TaskPromise<T>>;
  auto handle = Handle::from_promise(*this);
  return Task<T>(
      std::make_unique<detail::TaskFrame>(std::coroutine_handle<>(handle)));
}

/**
 * @brief 只保存执行结果、不返回业务值的协程类型。
 */
template <>
class Task<void> {
 public:
  struct promise_type : detail::TaskPromiseBase {
    Task<void> get_return_object() {
      auto handle = std::coroutine_handle<promise_type>::from_promise(*this);
      return Task<void>(
          std::make_unique<detail::TaskFrame>(std::coroutine_handle<>(handle)));
    }

    void return_void() const noexcept {}
    detail::TaskFinalAwaiter final_suspend() const noexcept { return {}; }
  };

  using Handle = std::coroutine_handle<promise_type>;

  class Awaiter {
   public:
    explicit Awaiter(Handle handle) noexcept : handle_(handle) {}

    bool await_ready() const noexcept { return handle_.done(); }

    template <typename ParentPromise>
    std::coroutine_handle<> await_suspend(
        std::coroutine_handle<ParentPromise> awaiting) noexcept {
      if constexpr (requires {
                      awaiting.promise().GetResumeHandle();
                    }) {
        handle_.promise().SetResumeHandle(
            awaiting.promise().GetResumeHandle());
      }
      handle_.promise().SetContinuation(awaiting);
      return handle_;
    }

    void await_resume() { handle_.promise().RethrowIfException(); }

   private:
    Handle handle_;
  };

  Task(const Task&) = delete;
  Task& operator=(const Task&) = delete;
  Task(Task&&) noexcept = default;
  Task& operator=(Task&&) noexcept = default;
  ~Task() = default;

  bool Done() const noexcept {
    if (!frame_) {
      return true;
    }
    return Handle::from_address(frame_->handle.address()).done();
  }

  void Resume() {
    if (!frame_) {
      return;
    }
    Handle handle = Handle::from_address(frame_->handle.address());
    if (!handle.done()) {
      handle.resume();
    }
  }

  void Reset() noexcept { frame_.reset(); }

  Awaiter operator co_await() & noexcept { return Awaiter{GetHandle()}; }
  Awaiter operator co_await() && noexcept { return Awaiter{GetHandle()}; }

  void ThrowIfException() const {
    if (!Done()) {
      throw std::logic_error("Task result requested before completion");
    }
    GetHandle().promise().RethrowIfException();
  }

 private:
  friend class TaskRunner<void>;

  explicit Task(std::unique_ptr<detail::TaskFrame> frame)
      : frame_(std::move(frame)) {}

  Handle GetHandle() const noexcept {
    return Handle::from_address(frame_->handle.address());
  }

  void SetResumeHandle(
      const std::weak_ptr<detail::ResumeHandle>& resume_handle) noexcept {
    GetHandle().promise().SetResumeHandle(resume_handle);
  }

  std::exception_ptr Exception() const noexcept {
    return GetHandle().promise().exception();
  }

  std::unique_ptr<detail::TaskFrame> frame_;
};

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_TASK_H_
