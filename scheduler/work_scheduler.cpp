#include "scheduler/work_scheduler.h"

#include <algorithm>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <pthread.h>
#include <sched.h>

namespace cyber {
namespace scheduler {
namespace {

std::vector<int> ParseCpuSet(const std::string& text) {
  std::vector<int> cpus;
  if (text.empty()) {
    return cpus;
  }

  std::size_t begin = 0;
  while (begin < text.size()) {
    const std::size_t comma = text.find(',', begin);
    const std::string part =
        text.substr(begin, comma == std::string::npos
                               ? std::string::npos
                               : comma - begin);
    const std::size_t dash = part.find('-');
    try {
      std::size_t consumed = 0;
      if (dash == std::string::npos) {
        const int cpu = std::stoi(part, &consumed);
        if (consumed != part.size()) {
          return {};
        }
        cpus.emplace_back(cpu);
      } else {
        const std::string first_text = part.substr(0, dash);
        const std::string last_text = part.substr(dash + 1);
        std::size_t first_consumed = 0;
        std::size_t last_consumed = 0;
        const int first =
            std::stoi(first_text, &first_consumed);
        const int last =
            std::stoi(last_text, &last_consumed);
        if (first_consumed != first_text.size() ||
            last_consumed != last_text.size() ||
            first > last) {
          return {};
        }
        for (int cpu = first; cpu <= last; ++cpu) {
          cpus.emplace_back(cpu);
        }
      }
    } catch (...) {
      return {};
    }

    if (comma == std::string::npos) {
      break;
    }
    begin = comma + 1;
  }
  return cpus;
}

void ApplyCpuSet(const std::string& cpuset) {
  const std::vector<int> cpus = ParseCpuSet(cpuset);
  cpu_set_t set;
  CPU_ZERO(&set);
  bool has_valid_cpu = false;
  for (const int cpu : cpus) {
    if (cpu >= 0 && cpu < CPU_SETSIZE) {
      CPU_SET(cpu, &set);
      has_valid_cpu = true;
    }
  }
  if (has_valid_cpu) {
    // 配置只表达期望的 CPU 亲和性。容器或非特权进程可能没有权限，此时
    // 保留系统选择执行 CPU 的行为，不让无关线程因配置失败而无法启动。
    (void)::pthread_setaffinity_np(
        ::pthread_self(), sizeof(set), &set);
  }
}

int ToSchedulingPolicy(const std::string& policy) {
  if (policy == "SCHED_FIFO") {
    return SCHED_FIFO;
  }
  if (policy == "SCHED_RR") {
    return SCHED_RR;
  }
  return SCHED_OTHER;
}

void ApplyThreadConfiguration(const std::string& cpuset,
                              const std::string& policy,
                              const int priority) {
  ApplyCpuSet(cpuset);

  sched_param parameter{};
  const int scheduling_policy = ToSchedulingPolicy(policy);
  parameter.sched_priority =
      scheduling_policy == SCHED_OTHER ? 0 : priority;
  // 实时调度通常需要 CAP_SYS_NICE。无权限时 pthread_setschedparam 会失败，
  // 线程自动保持默认策略；调度器仍可正常执行。
  (void)::pthread_setschedparam(
      ::pthread_self(), scheduling_policy, &parameter);
}

}  // namespace

class WorkScheduler::WorkerGroup
    : public std::enable_shared_from_this<WorkerGroup> {
 public:
  struct WorkItem {
    std::uint32_t priority = 0;
    std::uint64_t sequence = 0;
    std::string task_name;
    std::shared_ptr<std::function<void()>> task;
  };

  struct LowerPriority {
    bool operator()(const WorkItem& lhs, const WorkItem& rhs) const noexcept {
      if (lhs.priority != rhs.priority) {
        return lhs.priority < rhs.priority;
      }
      // priority_queue 的 top 是“最大项”。同一优先级下 sequence 越小越先
      // 执行，因此把较晚提交的任务判为更小项，避免 priority_queue 将其置顶。
      return lhs.sequence > rhs.sequence;
    }
  };

  WorkerGroup(std::string name,
              const std::size_t worker_count,
              const std::size_t capacity,
              std::string cpuset,
              std::string policy,
              const int priority)
      : name_(std::move(name)),
        capacity_(capacity),
        cpuset_(std::move(cpuset)),
        policy_(std::move(policy)),
        priority_(priority) {
    if (worker_count == 0) {
      throw std::invalid_argument("worker group requires at least one worker");
    }

    worker_count_ = worker_count;
  }

  ~WorkerGroup() { Shutdown(); }

  void Start() {
    auto self = shared_from_this();
    workers_.reserve(worker_count_);
    try {
      for (std::size_t index = 0; index < worker_count_; ++index) {
        workers_.emplace_back([self] { self->Run(); });
      }
    } catch (...) {
      Shutdown();
      throw;
    }
  }

  bool Enqueue(const std::uint32_t priority,
               const std::string& task_name,
               std::shared_ptr<std::function<void()>> task) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (stopping_) {
      return false;
    }
    if (capacity_ != 0) {
      space_cv_.wait(lock, [this] {
        return stopping_ || queue_.size() < capacity_;
      });
      if (stopping_) {
        return false;
      }
    }

    queue_.push(WorkItem{priority, next_sequence_++, task_name,
                         std::move(task)});
    work_cv_.notify_one();
    return true;
  }

  std::size_t WorkerCount() const noexcept {
    return worker_count_;
  }

  WorkScheduler::GroupStats Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return WorkScheduler::GroupStats{
        name_, worker_count_, busy_workers_,
        queue_.size(), capacity_};
  }

  void Shutdown() {
    std::lock_guard<std::mutex> shutdown_lock(shutdown_mutex_);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (stopping_ && workers_.empty()) {
        return;
      }
      stopping_ = true;
    }
    work_cv_.notify_all();
    space_cv_.notify_all();

    for (auto& worker : workers_) {
      if (worker.joinable()) {
        if (worker.get_id() == std::this_thread::get_id()) {
          // worker 内部直接关闭整个调度器会等待自己 join，必然死锁。把线程
          // 置于可销毁状态并跳过自身，避免 std::thread 析构 terminate。
          worker.detach();
          continue;
        }
        worker.join();
      }
    }
    workers_.clear();
  }

 private:
  void Run() {
    ApplyThreadConfiguration(cpuset_, policy_, priority_);
    while (true) {
      std::shared_ptr<std::function<void()>> task;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        work_cv_.wait(lock, [this] {
          return stopping_ || !queue_.empty();
        });
        if (stopping_ && queue_.empty()) {
          return;
        }

        // priority_queue::top 返回 const 引用。WorkItem 中的任务本身是
        // shared_ptr，复制指针即可安全移出，不需要 const_cast。
        task = queue_.top().task;
        ++busy_workers_;
        queue_.pop();
      }
      space_cv_.notify_one();

      if (task != nullptr && *task) {
        try {
          (*task)();
        } catch (...) {
          // packaged_task 会把业务异常记录到 future；这里只兜底队列中可能
          // 放入的非业务函数，异常不能逃出 worker 触发 std::terminate。
        }
      }
      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (busy_workers_ > 0) {
          --busy_workers_;
        }
      }
    }
  }

  std::string name_;
  std::size_t worker_count_ = 0;
  std::size_t capacity_ = 0;
  std::string cpuset_;
  std::string policy_;
  int priority_ = 0;

  mutable std::mutex mutex_;
  std::condition_variable work_cv_;
  std::condition_variable space_cv_;
  std::priority_queue<
      WorkItem, std::vector<WorkItem>, LowerPriority>
      queue_;
  std::uint64_t next_sequence_ = 0;
  std::size_t busy_workers_ = 0;
  bool stopping_ = false;

  std::mutex shutdown_mutex_;
  std::vector<std::thread> workers_;
};

WorkScheduler::WorkScheduler(config::SchedulerConf config)
    : config_(std::move(config)) {
  if (config_.policy != "classic" &&
      config_.policy != "choreography") {
    throw std::invalid_argument(
        "scheduler policy must be classic or choreography");
  }

  ApplyProcessCpuSet();
  if (config_.policy == "choreography") {
    ConfigureChoreographyGroups();
  } else {
    ConfigureClassicGroups();
  }
}

WorkScheduler::~WorkScheduler() { Shutdown(); }

std::shared_ptr<WorkScheduler::WorkerGroup>
WorkScheduler::CreateGroup(const std::string& name,
                           const std::uint32_t processor_num,
                           const std::string& cpuset,
                           const std::string& processor_policy,
                           const int32_t processor_prio) {
  if (groups_.find(name) != groups_.end()) {
    throw std::invalid_argument(
        "duplicate scheduler group: " + name);
  }

  const std::uint32_t workers =
      std::max<std::uint32_t>(1, processor_num);
  auto group = std::make_shared<WorkerGroup>(
      name, workers, config_.max_task_queue_size, cpuset,
      processor_policy, processor_prio);
  // worker 线程持有 shared_ptr<WorkerGroup>，因此即使 Shutdown 在某个
  // worker 任务内被调用，当前线程脱离后也能安全走完 Run 并释放对象。
  group->Start();
  groups_.emplace(name, group);
  all_groups_.emplace_back(group);
  worker_count_ += workers;
  return group;
}

void WorkScheduler::ConfigureClassicGroups() {
  if (config_.classic_conf.groups.empty()) {
    config::SchedGroup group;
    group.name = "default_grp";
    group.processor_num = config_.default_proc_num;
    config_.classic_conf.groups.emplace_back(std::move(group));
  }

  for (std::size_t index = 0;
       index < config_.classic_conf.groups.size(); ++index) {
    const auto& group_config = config_.classic_conf.groups[index];
    const std::string group_name =
        group_config.name.empty()
            ? (index == 0 ? "default_grp"
                          : "group_" + std::to_string(index))
            : group_config.name;
    auto group = CreateGroup(
        group_name, group_config.processor_num, group_config.cpuset,
        group_config.processor_policy, group_config.processor_prio);

    if (index == 0) {
      // 与原版 SchedulerClassic 一致：第一个配置组也是所有未显式配置任务的
      // 默认路由。没有配置组时，上面创建的 default_grp 同样承担该职责。
      default_group_ = group;
    }

    for (const auto& task : group_config.tasks) {
      if (task.name.empty()) {
        throw std::invalid_argument(
            "classic scheduler task name cannot be empty");
      }
      if (task_routes_.find(task.name) != task_routes_.end()) {
        throw std::invalid_argument(
            "duplicate classic scheduler task: " + task.name);
      }
      task_routes_.emplace(task.name, Route{group, task.prio});
    }
  }
}

void WorkScheduler::ConfigureChoreographyGroups() {
  const auto& conf = config_.choreography_conf;
  const std::uint32_t dedicated_count =
      conf.choreography_processor_num;

  for (std::uint32_t index = 0;
       index < dedicated_count; ++index) {
    (void)CreateGroup(
        "choreography_" + std::to_string(index), 1,
        conf.choreography_cpuset,
        conf.choreography_processor_policy,
        conf.choreography_processor_prio);
  }

  default_group_ = CreateGroup(
      "pool", conf.pool_processor_num, conf.pool_cpuset,
      conf.pool_processor_policy, conf.pool_processor_prio);

  for (const auto& task : conf.tasks) {
    if (task.name.empty()) {
      throw std::invalid_argument(
          "choreography scheduler task name cannot be empty");
    }
    if (task_routes_.find(task.name) != task_routes_.end()) {
      throw std::invalid_argument(
          "duplicate choreography scheduler task: " + task.name);
    }
    auto group = task.processor < dedicated_count
                     ? groups_.at(
                           "choreography_" +
                           std::to_string(task.processor))
                     : default_group_;
    task_routes_.emplace(task.name, Route{group, task.prio});
  }
}

WorkScheduler::Route WorkScheduler::ResolveRoute(
    const std::string& task_name) const {
  if (stopping_.load(std::memory_order_acquire)) {
    return {};
  }
  auto it = task_routes_.find(task_name);
  if (it != task_routes_.end()) {
    return it->second;
  }
  return Route{default_group_, 0};
}

bool WorkScheduler::Enqueue(
    const Route& route,
    const std::string& task_name,
    std::shared_ptr<std::function<void()>> task) {
  if (route.group == nullptr) {
    return false;
  }
  return route.group->Enqueue(
      route.priority, task_name, std::move(task));
}

void WorkScheduler::ApplyProcessCpuSet() {
  ApplyCpuSet(config_.process_level_cpuset);
}

void WorkScheduler::Shutdown() {
  std::lock_guard<std::mutex> lock(shutdown_mutex_);
  if (shutdown_started_) {
    return;
  }
  shutdown_started_ = true;
  stopping_.store(true, std::memory_order_release);

  // 这里持锁是为了让并发 Shutdown 等待前一次 join 完成。Submit 只读原子
  // stopping_，不会进入这把锁。
  for (const auto& group : all_groups_) {
    group->Shutdown();
  }
}

WorkScheduler::Stats WorkScheduler::Snapshot() const {
  Stats stats;
  stats.policy = config_.policy;
  stats.worker_count = worker_count_;
  stats.groups.reserve(all_groups_.size());
  for (const auto& group : all_groups_) {
    GroupStats group_stats = group->Snapshot();
    stats.busy_workers += group_stats.busy_workers;
    stats.queued_tasks += group_stats.queued_tasks;
    stats.groups.emplace_back(std::move(group_stats));
  }
  return stats;
}

}  // namespace scheduler
}  // namespace cyber
