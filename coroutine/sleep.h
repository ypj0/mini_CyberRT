#pragma once

#ifndef CYBER_COROUTINE_SLEEP_H_
#define CYBER_COROUTINE_SLEEP_H_

#include <chrono>
#include <coroutine>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>

#include "coroutine/resume_handle.h"
#include "coroutine/task_context.h"
#include "coroutine/timer_service.h"

namespace cyber {
namespace coroutine {

/**
 * @brief 非阻塞挂起当前任务，到期后通过原 TaskRunner 恢复。
 *
 * SleepFor 不创建线程，也不在 Executor 上 sleep_for。它只向 TimerService
 * 登记到期时间；真正恢复仍由 Executor 决定在哪条线程执行。
 *
 * 传入 TaskContext 后，停止信号会与定时器竞争同一个一次性恢复资格。谁先
 * 到达谁安排恢复，另一个来源不会重复 Resume。
 */
template <typename Rep, typename Period>
class SleepAwaitable {
  struct SleepState {
    std::mutex mutex;
    bool claimed = false;
    std::weak_ptr<detail::ResumeHandle> resume_handle;
    std::coroutine_handle<> suspended;

    void Trigger() noexcept {
      std::weak_ptr<detail::ResumeHandle> runner;
      std::coroutine_handle<> handle;
      {
        std::lock_guard<std::mutex> lock(mutex);
        if (claimed) {
          return;
        }
        claimed = true;
        runner = resume_handle;
        handle = suspended;
      }

      if (auto strong_runner = runner.lock()) {
        strong_runner->ScheduleResume(handle);
      }
    }
  };

 public:
  explicit SleepAwaitable(std::chrono::duration<Rep, Period> delay,
                          TaskContext* context = nullptr)
      : delay_(delay),
        context_(context),
        state_(std::make_shared<SleepState>()) {}

  bool await_ready() const noexcept {
    return delay_ <= std::chrono::duration<Rep, Period>::zero() ||
           (context_ != nullptr && context_->StopRequested());
  }

  template <typename Promise>
  bool await_suspend(std::coroutine_handle<Promise> handle) {
    auto resume_handle = handle.promise().GetResumeHandle();
    if (resume_handle.expired()) {
      error_ = std::make_exception_ptr(std::runtime_error(
          "SleepFor must run inside a Task started by RunTask"));
      return false;
    }

    const auto state = state_;
    TaskContext* const context = context_;
    const std::coroutine_handle<> suspended = handle;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->resume_handle = resume_handle;
      state->suspended = suspended;
      state->claimed = false;
    }

    if (context != nullptr && context->StopRequested()) {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->claimed = true;
      return false;
    }

    std::shared_ptr<CancellationRegistration> cancellation;
    if (context != nullptr) {
      cancellation =
          std::make_shared<CancellationRegistration>(
              [state] { state->Trigger(); });
      cancellation_ = cancellation;
    }

    TimerService::Instance().ScheduleAfter(delay_,
                                           [state] { state->Trigger(); });

    if (context != nullptr) {
      // 可能立即触发并安排恢复，调用后不再访问 this。
      context->Register(cancellation);
    }
    return true;
  }

  void await_resume() const {
    if (error_) {
      std::rethrow_exception(error_);
    }
  }

 private:
  std::chrono::duration<Rep, Period> delay_;
  TaskContext* context_ = nullptr;
  std::shared_ptr<SleepState> state_;
  std::shared_ptr<CancellationRegistration> cancellation_;
  std::exception_ptr error_;
};

template <typename Rep, typename Period>
SleepAwaitable<Rep, Period> SleepFor(
    std::chrono::duration<Rep, Period> delay,
    TaskContext* context = nullptr) {
  return SleepAwaitable<Rep, Period>(delay, context);
}

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_SLEEP_H_
