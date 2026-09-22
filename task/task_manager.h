#pragma once

#ifndef CYBER_TASK_TASK_MANAGER_H_
#define CYBER_TASK_TASK_MANAGER_H_

#include <atomic>
#include <cstddef>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

#include "config/scheduler_conf.h"
#include "scheduler/work_scheduler.h"

namespace cyber {

/**
 * @brief 普通函数任务的进程级入口，适配 CMW TaskManager 与 Scheduler。
 *
 * 原版 TaskManager 通过长期 CRoutine 轮询共享队列；本项目把同样的职责拆开：
 * WorkScheduler 负责 CPU 配置和 Classic/Choreography 路由，TaskManager
 * 负责创建 `packaged_task`、把结果交给 future，并提供关闭语义。
 *
 * `Instance()` 是默认进程级入口，适合使用默认配置。需要指定调度组时，可以
 * 直接构造 TaskManager，或者调用 `Instance(..., config)` 初始化一次。
 */
class TaskManager {
 public:
  explicit TaskManager(config::SchedulerConf config = {});
  ~TaskManager();

  TaskManager(const TaskManager&) = delete;
  TaskManager& operator=(const TaskManager&) = delete;

  /**
   * @brief 获取进程级实例。
   *
   * 首次创建时读取 GlobalData 中已加载的 scheduler_conf。
   * create_if_needed=false 只查询，不会创建。
   */
  static TaskManager* Instance(bool create_if_needed = true);

  /**
   * @brief 使用显式调度配置创建进程级实例。
   *
   * 配置只对第一次创建生效；后续调用返回已有实例。需要在并发启动前配置时
   * 也可使用独立 TaskManager(config) 对象。
   */
  static TaskManager* InstanceWithConfig(
      const config::SchedulerConf& config,
      bool create_if_needed = true);

  /**
   * @brief 兼容 CMW 的单例清理入口。
   *
   * 只关闭并等待现有实例，不释放静态单例指针，避免其他线程仍在使用时发生
   * 悬空访问。
   */
  static void CleanUp();

  /**
   * @brief 提交任务到默认路由。
   *
   * 调度器已关闭时返回无效 future，不抛异常。这个失败语义与项目现有实时
   * ThreadPool 一致；调用者应检查 future.valid()。
   */
  template <typename F, typename... Args>
  auto Enqueue(F&& function, Args&&... args)
      -> std::future<std::invoke_result_t<F&&, Args&&...>> {
    return EnqueueNamed(
        std::string{}, std::forward<F>(function),
        std::forward<Args>(args)...);
  }

  /**
   * @brief 按任务名查找调度路由并提交。
   *
   * Classic 配置中的任务名对应某个 group；Choreography 配置中的任务名对应
   * 固定 processor。未配置名称进入默认路由。
   */
  template <typename F, typename... Args>
  auto EnqueueNamed(const std::string& task_name,
                    F&& function, Args&&... args)
      -> std::future<std::invoke_result_t<F&&, Args&&...>> {
    using Result = std::invoke_result_t<F&&, Args&&...>;
    if (stopped_.load(std::memory_order_acquire) ||
        scheduler_ == nullptr) {
      return std::future<Result>();
    }
    return scheduler_->Submit(
        task_name, std::forward<F>(function),
        std::forward<Args>(args)...);
  }

  /**
   * @brief 停止接收新任务，执行完已入队任务并 join 工作线程。
   */
  void Shutdown();

  bool stopped() const noexcept {
    return stopped_.load(std::memory_order_acquire);
  }
  std::size_t WorkerCount() const noexcept {
    return scheduler_ == nullptr ? 0 : scheduler_->WorkerCount();
  }

  /**
   * @brief 返回调度器当前统计快照，供 SysMo 等只读监控使用。
   */
  std::optional<scheduler::WorkScheduler::Stats>
  SchedulerSnapshot() const {
    if (stopped_.load(std::memory_order_acquire) ||
        scheduler_ == nullptr) {
      return std::nullopt;
    }
    return scheduler_->Snapshot();
  }

 private:
  std::unique_ptr<scheduler::WorkScheduler> scheduler_;
  std::atomic<bool> stopped_{false};
};

}  // namespace cyber

#endif  // CYBER_TASK_TASK_MANAGER_H_
