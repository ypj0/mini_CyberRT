#pragma once

#ifndef CYBER_DATA_DATA_WAIT_H_
#define CYBER_DATA_DATA_WAIT_H_

#include <coroutine>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "coroutine/resume_handle.h"
#include "coroutine/task_context.h"
#include "data/data_visitor.h"

namespace cyber {
namespace data {
namespace detail {

/**
 * @brief 把一次 DataNotifier 通知转换成 Task 中的 co_await。
 *
 * 一个 DataVisitor 在任一时刻只应有一个协程等待者。等待对象把通知回调绑定到
 * 当前 coroutine，但不直接 resume：通知线程只请求 TaskRunner 向 Executor
 * 投递恢复动作。
 *
 * 通知丢失窗口通过 Notifier::Generation() 消除：
 * 1. 注册回调之前读取代次；
 * 2. 注册回调；
 * 3. 再读代次；如果发生变化，本次数据已经在等待期间到达。
 */
template <typename Result, typename FetchFunction>
class DataWaitAwaitable {
  struct WaitState {
    std::mutex mutex;
    bool claimed = false;
    std::weak_ptr<coroutine::detail::ResumeHandle> resume_handle;
    std::coroutine_handle<> suspended;

    void Trigger() noexcept {
      std::weak_ptr<coroutine::detail::ResumeHandle> runner;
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
  DataWaitAwaitable(DataVisitorBase& visitor, FetchFunction fetch,
                    coroutine::TaskContext* context = nullptr)
      : visitor_(visitor),
        fetch_(std::move(fetch)),
        context_(context),
        state_(std::make_shared<WaitState>()) {}

  DataWaitAwaitable(const DataWaitAwaitable&) = delete;
  DataWaitAwaitable& operator=(const DataWaitAwaitable&) = delete;
  DataWaitAwaitable(DataWaitAwaitable&&) noexcept = default;
  DataWaitAwaitable& operator=(DataWaitAwaitable&&) noexcept = delete;

  bool await_ready() {
    if (context_ != nullptr && context_->StopRequested()) {
      return true;
    }
    auto result = fetch_();
    if (result) {
      immediate_result_.emplace(std::move(*result));
      return true;
    }
    return false;
  }

  template <typename Promise>
  bool await_suspend(std::coroutine_handle<Promise> handle) {
    auto resume_handle = handle.promise().GetResumeHandle();
    if (resume_handle.expired()) {
      error_ = std::make_exception_ptr(std::runtime_error(
          "WaitForData must run inside a Task started by RunTask"));
      return false;
    }

    // 回调注册以后，收到通知的执行线程可能立即恢复并销毁当前 awaiter。
    // 因此注册之后只能使用值拷贝的局部变量，不能继续通过 this 访问成员。
    const auto state = state_;
    DataVisitorBase* const visitor = &visitor_;
    coroutine::TaskContext* const context = context_;
    std::coroutine_handle<> suspended = handle;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->resume_handle = resume_handle;
      state->claimed = false;
      state->suspended = suspended;
    }

    if (context != nullptr && context->StopRequested()) {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->claimed = true;
      return false;
    }

    std::shared_ptr<coroutine::CancellationRegistration> cancellation;
    if (context != nullptr) {
      cancellation =
          std::make_shared<coroutine::CancellationRegistration>(
              [state] { state->Trigger(); });
      // 在注册外部回调之前保存到 awaiter；之后即使并发恢复并销毁 awaiter，
      // 也只通过局部 shared_ptr 完成注册，不再访问 this。
      cancellation_ = cancellation;
    }

    const std::uint64_t before = visitor->NotificationGeneration();
    visitor->RegisterNotifyCallback([state] { state->Trigger(); });

    const std::uint64_t after = visitor->NotificationGeneration();
    bool should_suspend = true;
    {
      std::lock_guard<std::mutex> lock(state->mutex);
      if (!state->claimed &&
          (after != before ||
           (context != nullptr && context->StopRequested()))) {
        // 通知或停止发生在注册前，但回调还没有抢到恢复权。由当前线程直接
        // 结束挂起，await_resume 会再次 TryFetch 或返回取消结果。
        state->claimed = true;
        should_suspend = false;
      }
    }

    if (!should_suspend) {
      return false;
    }

    if (context != nullptr) {
      // 这是等待注册的最后一步。Register 可能立即触发取消回调并安排恢复，
      // 因此调用后不能再访问 this 的成员。
      context->Register(cancellation);
    }
    return true;
  }

  std::optional<Result> await_resume() {
    if (error_) {
      std::rethrow_exception(error_);
    }
    if (context_ != nullptr && context_->StopRequested()) {
      return std::nullopt;
    }
    if (immediate_result_) {
      return std::move(immediate_result_);
    }
    return fetch_();
  }

 private:
  DataVisitorBase& visitor_;
  FetchFunction fetch_;
  coroutine::TaskContext* context_ = nullptr;
  std::shared_ptr<WaitState> state_;
  std::shared_ptr<coroutine::CancellationRegistration> cancellation_;
  std::optional<Result> immediate_result_;
  std::exception_ptr error_;
};

}  // namespace detail

/**
 * @brief 在 Task 中异步等待单 Channel 的下一条数据。
 *
 * 返回 optional：通常成功时包含 shared_ptr<M0>。如果收到通知但数据已被其他
 * 读取者消费，返回空 optional，调用者可以在循环中再次 co_await。
 */
template <typename M0>
auto WaitForData(DataVisitor<M0>& visitor,
                 coroutine::TaskContext* context = nullptr) {
  using Result = std::shared_ptr<M0>;
  auto fetch = [&visitor]() -> std::optional<Result> {
    std::shared_ptr<M0> message;
    if (!visitor.TryFetch(message)) {
      return std::nullopt;
    }
    return Result{std::move(message)};
  };
  return detail::DataWaitAwaitable<Result, decltype(fetch)>(
      visitor, std::move(fetch), context);
}

template <typename M0, typename M1>
auto WaitForData(DataVisitor<M0, M1>& visitor,
                 coroutine::TaskContext* context = nullptr) {
  using Result = std::tuple<std::shared_ptr<M0>, std::shared_ptr<M1>>;
  auto fetch = [&visitor]() -> std::optional<Result> {
    std::shared_ptr<M0> message0;
    std::shared_ptr<M1> message1;
    if (!visitor.TryFetch(message0, message1)) {
      return std::nullopt;
    }
    return Result{std::move(message0), std::move(message1)};
  };
  return detail::DataWaitAwaitable<Result, decltype(fetch)>(
      visitor, std::move(fetch), context);
}

template <typename M0, typename M1, typename M2>
auto WaitForData(DataVisitor<M0, M1, M2>& visitor,
                 coroutine::TaskContext* context = nullptr) {
  using Result =
      std::tuple<std::shared_ptr<M0>, std::shared_ptr<M1>,
                 std::shared_ptr<M2>>;
  auto fetch = [&visitor]() -> std::optional<Result> {
    std::shared_ptr<M0> message0;
    std::shared_ptr<M1> message1;
    std::shared_ptr<M2> message2;
    if (!visitor.TryFetch(message0, message1, message2)) {
      return std::nullopt;
    }
    return Result{std::move(message0), std::move(message1),
                  std::move(message2)};
  };
  return detail::DataWaitAwaitable<Result, decltype(fetch)>(
      visitor, std::move(fetch), context);
}

template <typename M0, typename M1, typename M2, typename M3>
auto WaitForData(DataVisitor<M0, M1, M2, M3>& visitor,
                 coroutine::TaskContext* context = nullptr) {
  using Result =
      std::tuple<std::shared_ptr<M0>, std::shared_ptr<M1>,
                 std::shared_ptr<M2>, std::shared_ptr<M3>>;
  auto fetch = [&visitor]() -> std::optional<Result> {
    std::shared_ptr<M0> message0;
    std::shared_ptr<M1> message1;
    std::shared_ptr<M2> message2;
    std::shared_ptr<M3> message3;
    if (!visitor.TryFetch(message0, message1, message2, message3)) {
      return std::nullopt;
    }
    return Result{std::move(message0), std::move(message1),
                  std::move(message2), std::move(message3)};
  };
  return detail::DataWaitAwaitable<Result, decltype(fetch)>(
      visitor, std::move(fetch), context);
}

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_DATA_WAIT_H_
