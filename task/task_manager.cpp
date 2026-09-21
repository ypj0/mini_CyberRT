#include "task/task_manager.h"

#include <atomic>
#include <mutex>
#include <utility>

#include "common/global_data.h"

namespace cyber {
namespace {

struct SingletonState {
  std::atomic<TaskManager*> instance{nullptr};
  std::once_flag once;
};

SingletonState& GetSingletonState() {
  static SingletonState state;
  return state;
}

TaskManager* GetOrCreateTaskManager(
    const bool create_if_needed,
    const config::SchedulerConf* explicit_config) {
  SingletonState& state = GetSingletonState();
  if (create_if_needed) {
    std::call_once(state.once, [&] {
      config::SchedulerConf selected;
      if (explicit_config != nullptr) {
        selected = *explicit_config;
      } else if (auto* global = common::GlobalData::Instance();
                 global != nullptr) {
        selected = global->Config().scheduler_conf;
      }

      auto* manager = new TaskManager(std::move(selected));
      state.instance.store(manager, std::memory_order_release);
    });
  }
  return state.instance.load(std::memory_order_acquire);
}

}  // namespace

TaskManager::TaskManager(config::SchedulerConf config)
    : scheduler_(
          std::make_unique<scheduler::WorkScheduler>(std::move(config))) {}

TaskManager::~TaskManager() { Shutdown(); }

TaskManager* TaskManager::Instance(const bool create_if_needed) {
  return GetOrCreateTaskManager(create_if_needed, nullptr);
}

TaskManager* TaskManager::InstanceWithConfig(
    const config::SchedulerConf& config,
    const bool create_if_needed) {
  return GetOrCreateTaskManager(create_if_needed, &config);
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
