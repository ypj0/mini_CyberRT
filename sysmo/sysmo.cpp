#include "sysmo/sysmo.h"

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include "common/environment.h"
#include "common/log.h"
#include "common/util.h"
#include "task/task_manager.h"

namespace cyber {
namespace {

bool MonitorEnabledByEnvironment() {
  const int legacy =
      common::ToInt<int>(common::GetEnv("sysmo_start"), 0);
  const int current =
      common::ToInt<int>(common::GetEnv("CYBER_SYSMO_START"), 0);
  return legacy != 0 || current != 0;
}

int IntervalFromEnvironment() {
  const std::string current =
      common::GetEnv("CYBER_SYSMO_INTERVAL_MS");
  if (!current.empty()) {
    return common::ToInt<int>(current, 100);
  }
  const std::string legacy =
      common::GetEnv("sysmo_interval_ms");
  return legacy.empty()
             ? 100
             : common::ToInt<int>(legacy, 100);
}

}  // namespace

SysMo::SysMo() { Start(); }

SysMo::~SysMo() { Shutdown(); }

SysMo* SysMo::Instance(const bool create_if_needed) {
  static std::atomic<SysMo*> instance{nullptr};
  static std::mutex mutex;
  if (create_if_needed &&
      instance.load(std::memory_order_acquire) == nullptr) {
    std::lock_guard<std::mutex> lock(mutex);
    if (instance.load(std::memory_order_relaxed) == nullptr) {
      instance.store(new SysMo(), std::memory_order_release);
    }
  }
  return instance.load(std::memory_order_acquire);
}

void SysMo::CleanUp() {
  SysMo* sysmo = Instance(false);
  if (sysmo != nullptr) {
    sysmo->Shutdown();
  }
}

void SysMo::Start() {
  if (!MonitorEnabledByEnvironment()) {
    return;
  }
  try {
    (void)ForceStart(IntervalFromEnvironment());
  } catch (...) {
    // 系统不允许创建监控线程时，不让可选监控功能破坏业务进程启动。
  }
}

bool SysMo::ForceStart(const int interval_ms) {
  std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
  if (shutdown_.load(std::memory_order_acquire)) {
    return false;
  }
  if (started_.load(std::memory_order_acquire)) {
    return true;
  }
  if (interval_ms <= 0) {
    return false;
  }

  interval_ms_.store(
      std::clamp(interval_ms, 10, 60000),
      std::memory_order_release);
  started_.store(true, std::memory_order_release);
  try {
    worker_ = std::thread([this] { Checker(); });
  } catch (...) {
    started_.store(false, std::memory_order_release);
    throw;
  }
  return true;
}

void SysMo::Shutdown() {
  {
    std::lock_guard<std::mutex> lifecycle_lock(lifecycle_mutex_);
    if (!started_.exchange(false, std::memory_order_acq_rel)) {
      return;
    }
    shutdown_.store(true, std::memory_order_release);
  }
  cv_.notify_all();
  if (worker_.joinable()) {
    worker_.join();
  }
}

void SysMo::Checker() {
  std::unique_lock<std::mutex> lock(wait_mutex_);
  while (!shutdown_.load(std::memory_order_acquire)) {
    AINFO << CheckSchedulerStatus();
    cv_.wait_for(
        lock, std::chrono::milliseconds(
                  interval_ms_.load(std::memory_order_acquire)),
        [this] {
          return shutdown_.load(std::memory_order_acquire);
        });
  }
}

std::string SysMo::CheckSchedulerStatus(
    const TaskManager* task_manager) const {
  if (task_manager == nullptr) {
    task_manager = TaskManager::Instance(false);
  }

  std::ostringstream stream;
  stream << "pid=" << ::getpid()
         << " rss_bytes=" << ResidentBytes()
         << " threads=" << ThreadCount()
         << " timestamp_ns="
         << std::chrono::steady_clock::now()
                .time_since_epoch()
                .count();

  if (task_manager == nullptr) {
    stream << " scheduler=not_created";
    return stream.str();
  }
  const auto snapshot = task_manager->SchedulerSnapshot();
  if (!snapshot) {
    stream << " scheduler=stopped";
    return stream.str();
  }

  stream << " scheduler_policy=" << snapshot->policy
         << " workers=" << snapshot->worker_count
         << " busy=" << snapshot->busy_workers
         << " queued=" << snapshot->queued_tasks;
  for (const auto& group : snapshot->groups) {
    stream << " group[" << group.name << "]="
           << group.busy_workers << '/' << group.worker_count
           << " queued=" << group.queued_tasks
           << " cap=" << group.queue_capacity;
  }
  return stream.str();
}

std::uint64_t SysMo::ResidentBytes() {
  std::ifstream input("/proc/self/statm");
  std::uint64_t total_pages = 0;
  std::uint64_t resident_pages = 0;
  if (!(input >> total_pages >> resident_pages)) {
    return 0;
  }
  const long page_size = ::sysconf(_SC_PAGESIZE);
  if (page_size <= 0) {
    return 0;
  }
  const std::uint64_t bytes =
      resident_pages * static_cast<std::uint64_t>(page_size);
  return bytes;
}

std::uint32_t SysMo::ThreadCount() {
  std::ifstream input("/proc/self/status");
  std::string line;
  while (std::getline(input, line)) {
    constexpr const char* kPrefix = "Threads:";
    if (line.rfind(kPrefix, 0) != 0) {
      continue;
    }
    std::size_t begin = sizeof("Threads:") - 1U;
    while (begin < line.size() &&
           std::isspace(
               static_cast<unsigned char>(line[begin])) != 0) {
      ++begin;
    }
    const std::string value = line.substr(begin);
    return static_cast<std::uint32_t>(
        common::ToInt<std::uint32_t>(value, 0));
  }
  return 0;
}

}  // namespace cyber
