#pragma once

#ifndef CYBER_COROUTINE_THREAD_POOL_EXECUTOR_H_
#define CYBER_COROUTINE_THREAD_POOL_EXECUTOR_H_

#include <functional>
#include <memory>
#include <utility>

#include "base/thread_pool.h"
#include "coroutine/executor.h"

namespace cyber {
namespace coroutine {

/**
 * @brief 把现有 CyberRT ThreadPool 适配成协程 Executor。
 *
 * ThreadPool 的实时策略是在队列满时丢弃新任务。协程恢复动作不能像普通业务
 * 任务那样被静默丢弃，否则协程会永远停在等待状态。因此这里保留一份任务
 * 所有权；如果线程池拒绝入队，就在当前调用线程立即执行该恢复动作，保证协程
 * 机制至少能够继续推进。
 *
 * 如果业务对“必须在线程池线程恢复”有严格要求，应提供不会丢任务的
 * Executor，而不是依赖这里的降级行为。
 */
class ThreadPoolExecutor final : public Executor {
 public:
  explicit ThreadPoolExecutor(base::ThreadPool& pool) : pool_(pool) {}

  void Post(std::function<void()> task) override {
    auto owned_task =
        std::make_shared<std::function<void()>>(std::move(task));
    auto future = pool_.Enqueue(
        [owned_task] { (*owned_task)(); });

    if (!future.valid()) {
      (*owned_task)();
    }
  }

 private:
  base::ThreadPool& pool_;
};

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_THREAD_POOL_EXECUTOR_H_
