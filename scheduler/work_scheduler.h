#pragma once

#ifndef CYBER_SCHEDULER_WORK_SCHEDULER_H_
#define CYBER_SCHEDULER_WORK_SCHEDULER_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "config/scheduler_conf.h"

namespace cyber {
namespace scheduler {

/**
 * @brief 根据名称执行 Classic/Choreography 路由的函数任务调度器。
 *
 * 与原版 CMW 的长期 CRoutine 调度器相比，这里处理的是“提交后运行一次”的
 * 普通函数任务：
 *
 * - Classic：每个配置组拥有独立线程池；配置到组内的任务按优先级运行，
 *   未配置任务进入第一个组（没有配置组时创建 default_grp）。
 * - Choreography：每个 processor 是只有一个线程的固定执行单元；配置到
 *   processor 的任务始终由该线程执行，未配置任务进入公共 pool。
 * - 优先级数值越大越先执行；同优先级按提交顺序（FIFO）执行。
 * - max_task_queue_size 限制每组“等待中的任务”数量。队列满时 Submit
 *   阻塞等待，直到出现空位或调度器关闭，保持 CMW BlockWait 的背压语义。
 *
 * WorkScheduler 不处理协程挂起、数据等待等生命周期。需要可挂起的长期任务
 * 时仍应使用 Scheduler + TaskRunner，两者分别负责执行线程和协程状态。
 */
class WorkScheduler {
 public:
  struct GroupStats {
    std::string name;
    std::size_t worker_count = 0;
    std::size_t busy_workers = 0;
    std::size_t queued_tasks = 0;
    std::size_t queue_capacity = 0;
  };

  struct Stats {
    std::string policy;
    std::size_t worker_count = 0;
    std::size_t busy_workers = 0;
    std::size_t queued_tasks = 0;
    std::vector<GroupStats> groups;
  };

  explicit WorkScheduler(config::SchedulerConf config);
  ~WorkScheduler();

  WorkScheduler(const WorkScheduler&) = delete;
  WorkScheduler& operator=(const WorkScheduler&) = delete;

  /**
   * @brief 提交一个任务并返回 future。
   *
   * task_name 只用于查找配置路由，不要求全局唯一；同名任务共享同一条路由。
   * 调度器关闭或队列因关闭而中止等待时返回无效 future，调用者应检查
   * future.valid()。业务函数抛出的异常仍由 future.get() 原样重新抛出。
   */
  template <typename F, typename... Args>
  auto Submit(const std::string& task_name, F&& function, Args&&... args)
      -> std::future<std::invoke_result_t<F&&, Args&&...>> {
    using Result = std::invoke_result_t<F&&, Args&&...>;

    if (stopping_.load(std::memory_order_acquire)) {
      return std::future<Result>();
    }

    auto bound = std::make_tuple(
        std::forward<F>(function), std::forward<Args>(args)...);
    auto task = std::make_shared<std::packaged_task<Result()>>(
        [bound = std::move(bound)]() mutable -> Result {
          return std::apply(
              [](auto&& fn, auto&&... values) -> Result {
                if constexpr (std::is_void_v<Result>) {
                  std::invoke(
                      std::move(fn), std::move(values)...);
                  return;
                } else {
                  return std::invoke(
                      std::move(fn), std::move(values)...);
                }
              },
              std::move(bound));
        });

    std::future<Result> future = task->get_future();
    Route route = ResolveRoute(task_name);
    if (route.group == nullptr) {
      return std::future<Result>();
    }

    // std::function 要求目标可复制，因此队列保存共享所有权，不复制任务本身。
    auto runnable =
        std::make_shared<std::function<void()>>([task] { (*task)(); });
    if (!Enqueue(route, task_name, std::move(runnable))) {
      return std::future<Result>();
    }
    return future;
  }

  /**
   * @brief 停止接收任务，等待正在执行的任务完成，并 join 所有 worker。
   *
   * 已经进入队列的任务会继续执行。Shutdown 可以安全重复调用。
   */
  void Shutdown();

  std::size_t WorkerCount() const noexcept { return worker_count_; }
  const std::string& policy() const noexcept { return config_.policy; }
  Stats Snapshot() const;

 private:
  class WorkerGroup;

  struct Route {
    std::shared_ptr<WorkerGroup> group;
    std::uint32_t priority = 0;
  };

  std::shared_ptr<WorkerGroup> CreateGroup(
      const std::string& name,
      std::uint32_t processor_num,
      const std::string& cpuset,
      const std::string& processor_policy,
      int32_t processor_prio);
  void ConfigureClassicGroups();
  void ConfigureChoreographyGroups();
  bool Enqueue(
      const Route& route,
      const std::string& task_name,
      std::shared_ptr<std::function<void()>> task);
  Route ResolveRoute(const std::string& task_name) const;
  void ApplyProcessCpuSet();

  config::SchedulerConf config_;
  std::shared_ptr<WorkerGroup> default_group_;
  std::unordered_map<std::string, std::shared_ptr<WorkerGroup>> groups_;
  std::unordered_map<std::string, Route> task_routes_;
  std::vector<std::shared_ptr<WorkerGroup>> all_groups_;
  std::size_t worker_count_ = 0;

  std::atomic<bool> stopping_{false};
  mutable std::mutex shutdown_mutex_;
  bool shutdown_started_ = false;
};

}  // namespace scheduler
}  // namespace cyber

#endif  // CYBER_SCHEDULER_WORK_SCHEDULER_H_
