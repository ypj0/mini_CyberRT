#pragma once

#ifndef CYBER_SYSMO_SYSMO_H_
#define CYBER_SYSMO_SYSMO_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace cyber {

class TaskManager;

/**
 * @brief 周期采集进程和调度器状态的轻量监控器。
 *
 * CMW 的 SysMo 只在 sysmo_start 环境变量非零时启动，周期调用
 * Scheduler::CheckSchedStatus。这里保留相同的开关语义，并把日志扩展为：
 *
 * - 进程 ID、RSS 和线程数；
 * - TaskManager 的调度策略、worker 总数与忙碌数；
 * - 每个执行组的忙碌线程、排队任务和队列容量。
 *
 * 监控只读取快照，不参与任务调度。默认环境变量未开启时不会创建线程。
 */
class SysMo {
 public:
  ~SysMo();

  static SysMo* Instance(bool create_if_needed = true);
  static void CleanUp();

  /**
   * @brief 按 CMW 环境变量语义启动。
   *
   * `sysmo_start` 或 `CYBER_SYSMO_START` 为非零值时启动；间隔优先读取
   * `CYBER_SYSMO_INTERVAL_MS`，其次 `sysmo_interval_ms`，默认 100ms。
   */
  void Start();

  /**
   * @brief 显式启动监控线程，忽略环境变量。
   */
  bool ForceStart(int interval_ms = 100);

  void Shutdown();

  /**
   * @brief 生成一次状态文本。
   *
   * task_manager 为空时只查询已经创建的进程级 TaskManager，不会为了监控
   * 主动创建调度器。
   */
  std::string CheckSchedulerStatus(
      const TaskManager* task_manager = nullptr) const;

  int interval_ms() const noexcept {
    return interval_ms_.load(std::memory_order_acquire);
  }

  static std::uint64_t ResidentBytes();
  static std::uint32_t ThreadCount();

 private:
  SysMo();
  SysMo(const SysMo&) = delete;
  SysMo& operator=(const SysMo&) = delete;

  void Checker();

  std::atomic<bool> started_{false};
  std::atomic<bool> shutdown_{false};
  std::atomic<int> interval_ms_{100};
  std::mutex lifecycle_mutex_;
  std::mutex wait_mutex_;
  std::condition_variable cv_;
  std::thread worker_;
};

}  // namespace cyber

#endif  // CYBER_SYSMO_SYSMO_H_
