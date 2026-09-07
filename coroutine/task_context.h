#pragma once

#ifndef CYBER_COROUTINE_TASK_CONTEXT_H_
#define CYBER_COROUTINE_TASK_CONTEXT_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stop_token>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cyber {
namespace coroutine {
namespace detail {

class CancellationHub;

}  // namespace detail

/**
 * @brief 一次可取消等待的注册对象。
 *
 * awaitable 把它作为成员持有；TaskContext 只保存 weak_ptr。等待因为数据或
 * 定时到达而恢复后，awaitable 析构会释放该对象，上下文中的弱引用自然失效，
 * 不会长期积累已经结束的等待者。
 *
 * 停止线程调用 Trigger 时，会先在锁内取走 callback，再在锁外执行。这样
 * 注册对象可以在回调并发执行期间销毁，不会造成锁内析构或 use-after-free。
 */
class CancellationRegistration {
 public:
  using Callback = std::function<void()>;

  explicit CancellationRegistration(Callback callback)
      : callback_(std::move(callback)) {}

  CancellationRegistration(const CancellationRegistration&) = delete;
  CancellationRegistration& operator=(const CancellationRegistration&) = delete;

  ~CancellationRegistration();

  void Trigger() noexcept {
    Callback callback;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!active_) {
        return;
      }
      active_ = false;
      callback = std::move(callback_);
    }

    if (callback) {
      try {
        callback();
      } catch (...) {
        // 取消回调只负责唤醒协程，不能反向破坏 RequestStop。
      }
    }
  }

 private:
  friend class detail::CancellationHub;

  void Bind(const std::weak_ptr<detail::CancellationHub>& hub,
            const std::uint64_t id) noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    hub_ = hub;
    id_ = id;
  }

  std::mutex mutex_;
  bool active_ = true;
  Callback callback_;
  std::weak_ptr<detail::CancellationHub> hub_;
  std::uint64_t id_ = 0;
};

namespace detail {

/**
 * @brief TaskContext 与 CancellationRegistration 共用的线程安全注册表。
 *
 * 单独拆出 Hub 是为了让 Registration 在 TaskContext 已经销毁时仍能安全
 * 析构。Registration 只保存 Hub 的 weak_ptr，不会形成所有权循环。
 */
class CancellationHub
    : public std::enable_shared_from_this<CancellationHub> {
 public:
  void Add(const std::shared_ptr<CancellationRegistration>& registration) {
    if (registration == nullptr) {
      return;
    }

    bool trigger_now = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const std::uint64_t id = next_id_++;
      registration->Bind(weak_from_this(), id);
      if (stopped_) {
        trigger_now = true;
      } else {
        registrations_.emplace(id, registration);
      }
    }

    if (trigger_now) {
      registration->Trigger();
    }
  }

  void Remove(const std::uint64_t id) {
    if (id == 0) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    registrations_.erase(id);
  }

  void RequestStop() {
    std::vector<std::shared_ptr<CancellationRegistration>> registrations;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopped_ = true;
      registrations.reserve(registrations_.size());
      for (const auto& [id, weak_registration] : registrations_) {
        (void)id;
        if (auto registration = weak_registration.lock()) {
          registrations.emplace_back(std::move(registration));
        }
      }
      registrations_.clear();
    }

    for (const auto& registration : registrations) {
      registration->Trigger();
    }
  }

 private:
  std::mutex mutex_;
  bool stopped_ = false;
  std::uint64_t next_id_ = 1;
  std::unordered_map<
      std::uint64_t, std::weak_ptr<CancellationRegistration>>
      registrations_;
};

}  // namespace detail

inline CancellationRegistration::~CancellationRegistration() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    active_ = false;
    callback_ = {};
  }

  if (auto hub = hub_.lock()) {
    hub->Remove(id_);
  }
}

/**
 * @brief 单个协程任务共享的停止上下文。
 *
 * 对外公开 C++20 stop_token，供业务代码检查是否停止；内部额外保存可取消
 * awaitable 的弱引用注册，使 DataWait 和 SleepFor 可以在 RequestStop 时被
 * 立即唤醒。
 */
class TaskContext {
 public:
  TaskContext()
      : hub_(std::make_shared<detail::CancellationHub>()) {}

  TaskContext(const TaskContext&) = delete;
  TaskContext& operator=(const TaskContext&) = delete;

  std::stop_token GetStopToken() const noexcept {
    return stop_source_.get_token();
  }

  bool StopRequested() const noexcept {
    return stop_source_.get_token().stop_requested();
  }

  bool RequestStop() noexcept {
    const bool changed = stop_source_.request_stop();
    hub_->RequestStop();
    return changed;
  }

  /**
   * @brief 注册一个可取消等待。
   *
   * 调用点必须把 registration 保存在 awaitable 成员中。若上下文已经停止，
   * Register 会立即 Trigger；否则在 RequestStop 时触发一次。
   */
  void Register(
      const std::shared_ptr<CancellationRegistration>& registration) {
    hub_->Add(registration);
  }

 private:
  std::shared_ptr<detail::CancellationHub> hub_;
  std::stop_source stop_source_;
};

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_TASK_CONTEXT_H_
