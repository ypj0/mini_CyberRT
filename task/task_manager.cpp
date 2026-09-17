#include "task/task_manager.h"

#include <atomic>
#include <mutex>
#include <utility>

namespace cyber {

TaskManager::TaskManager(config::SchedulerConf config)
    : scheduler_(
          std::make_unique<scheduler::WorkScheduler>(std::move(config))) {}

TaskManager::~TaskManager() { Shutdown(); }

TaskManager* TaskManager::Instance(bool create_if_needed,
                                   const config::SchedulerConf& config) {
  // 单例使用原子指针，查询路径不需要重入 once_flag。首次创建完成后指针
  // 不再变化，因此后续调用可以安全地无锁读取。
  static std::atomic<TaskManager*> instance{nullptr};
  static std::once_flag once;
  if (create_if_needed) {
    std::call_once(once, [&config] {
      instance.store(new TaskManager(config),
                     std::memory_order_release);
    });
  }
  return instance.load(std::memory_order_acquire);
}

void TaskManager::CleanUp() {
  TaskManager* task_manager = Instance(false);
  if (task_manager != nullptr) {
    task_manager->Shutdown();
  }
}

void TaskManager::Shutdown() {
  if (stopped_.exchange(true, std::memory_order_acq_rel)) {
    return;
  }
  if (scheduler_ != nullptr) {
    scheduler_->Shutdown();
  }
}

}  // namespace cyber
