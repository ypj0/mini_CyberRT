#pragma once

#ifndef CYBER_SCHEDULER_RUNTIME_H_
#define CYBER_SCHEDULER_RUNTIME_H_

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <new>
#include <thread>

#include "base/thread_pool.h"
#include "coroutine/thread_pool_executor.h"
#include "scheduler/scheduler.h"

namespace cyber {
namespace scheduler {

/**
 * @brief Node/Subscriber 使用的进程级默认协程执行环境。
 *
 * CMW 使用全局 Scheduler 单例，把 Subscriber 回调从 RTPS/SHM 接收线程切到
 * 调度器线程。这里用项目已有的 ThreadPoolExecutor 和 C++20 Scheduler 提供
 * 等价的执行边界。
 */
class CoroutineRuntime {
 public:
  static CoroutineRuntime* Instance(bool create_if_needed = true) {
    static std::atomic<CoroutineRuntime*> instance{nullptr};
    static std::once_flag once;
    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }
    std::call_once(once, [] {
      instance.store(new (std::nothrow) CoroutineRuntime(),
                     std::memory_order_release);
    });
    return instance.load(std::memory_order_acquire);
  }

  Scheduler& scheduler() noexcept { return scheduler_; }

 private:
  CoroutineRuntime()
      : pool_(WorkerCount(), 8192),
        executor_(pool_),
        scheduler_(executor_) {}

  static std::size_t WorkerCount() noexcept {
    const unsigned hardware = std::thread::hardware_concurrency();
    return std::clamp<std::size_t>(hardware == 0 ? 2U : hardware, 2U, 4U);
  }

  // 构造顺序固定为 pool → executor → scheduler，析构时反向执行：
  // scheduler 先取消任务，executor 最后才失去底层线程池。
  base::ThreadPool pool_;
  coroutine::ThreadPoolExecutor executor_;
  Scheduler scheduler_;
};

}  // namespace scheduler
}  // namespace cyber

#endif  // CYBER_SCHEDULER_RUNTIME_H_
