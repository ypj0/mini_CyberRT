#include "event/perf_event_cache.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

namespace cyber {
namespace event {
namespace {

bool EnvironmentEnabled() {
  const char* value = std::getenv("CYBER_PERF_ENABLE");
  if (value == nullptr || value[0] == '\0') {
    return false;
  }
  const std::string text(value);
  return text != "0" && text != "false" && text != "FALSE";
}

PerfEventConfig DefaultEnvironmentConfig() {
  PerfEventConfig config;
  config.enabled = EnvironmentEnabled();
  const char* path = std::getenv("CYBER_PERF_FILE");
  if (path != nullptr && path[0] != '\0') {
    config.file_path = path;
  }
  return config;
}

std::string NormalizeFileName(std::string path) {
  std::replace(path.begin(), path.end(), ' ', '_');
  std::replace(path.begin(), path.end(), ':', '-');
  return path;
}

}  // namespace

PerfEventCache::PerfEventCache(PerfEventConfig config)
    : config_(std::move(config)) {
  (void)Start(config_);
}

PerfEventCache::~PerfEventCache() { Shutdown(); }

PerfEventCache* PerfEventCache::Instance(const bool create_if_needed) {
  static std::atomic<PerfEventCache*> instance{nullptr};
  if (instance.load(std::memory_order_acquire) != nullptr ||
      !create_if_needed) {
    return instance.load(std::memory_order_acquire);
  }
  static std::once_flag once;
  std::call_once(once, [] {
    instance.store(
        new PerfEventCache(DefaultEnvironmentConfig()),
                   std::memory_order_release);
  });
  return instance.load(std::memory_order_acquire);
}

bool PerfEventCache::Configure(const PerfEventConfig& config) {
  PerfEventCache* cache = Instance();
  if (cache == nullptr) {
    return false;
  }
  return cache->Start(config);
}

void PerfEventCache::CleanUp() {
  PerfEventCache* cache = Instance(false);
  if (cache != nullptr) {
    cache->Shutdown();
  }
}

bool PerfEventCache::Start(const PerfEventConfig& config) {
  std::lock_guard<std::mutex> lock(state_mutex_);
  if (initialized_) {
    return enabled_.load(std::memory_order_acquire);
  }
  if (shutdown_.load(std::memory_order_acquire)) {
    return false;
  }
  config_ = config;
  perf_file_ = NormalizeFileName(config.file_path);
  if (!config.enabled) {
    return true;
  }
  if (config.queue_size == 0 || config.flush_threshold == 0 ||
      perf_file_.empty()) {
    return false;
  }

  output_.open(perf_file_, std::ios::out | std::ios::trunc);
  if (!output_.is_open()) {
    return false;
  }
  if (!event_queue_.Init(config.queue_size)) {
    output_.close();
    return false;
  }

  shutdown_.store(false, std::memory_order_release);
  enabled_.store(true, std::memory_order_release);
  initialized_ = true;
  io_thread_ = std::thread([this] { Run(); });
  return true;
}

void PerfEventCache::AddTransportEvent(
    const TransPerf event_id,
    const std::uint64_t channel_id,
    const std::uint64_t msg_seq,
    const std::uint64_t stamp,
    const std::string& adder) {
  if (!enabled_.load(std::memory_order_acquire)) {
    return;
  }

  auto event = std::make_shared<TransportEvent>();
  event->set_eid(static_cast<int>(event_id));
  event->set_channel_id(channel_id);
  event->set_msg_seq(msg_seq);
  event->set_stamp(stamp);
  event->set_adder(adder);

  std::lock_guard<std::mutex> lock(state_mutex_);
  if (shutdown_.load(std::memory_order_acquire) ||
      !enabled_.load(std::memory_order_acquire) ||
      !event_queue_.Enqueue(std::move(event))) {
    dropped_events_.fetch_add(1, std::memory_order_relaxed);
  }
}

void PerfEventCache::AddSchedEvent(
    const int event_id,
    const std::uint64_t coroutine_id,
    const int coroutine_state,
    const int processor_id,
    const std::uint64_t stamp) {
  if (!enabled_.load(std::memory_order_acquire)) {
    return;
  }

  auto event = std::make_shared<SchedEvent>();
  event->set_eid(event_id);
  event->set_cr_id(coroutine_id);
  event->set_cr_state(coroutine_state);
  event->set_proc_id(processor_id);
  event->set_stamp(stamp);

  std::lock_guard<std::mutex> lock(state_mutex_);
  if (shutdown_.load(std::memory_order_acquire) ||
      !enabled_.load(std::memory_order_acquire) ||
      !event_queue_.Enqueue(std::move(event))) {
    dropped_events_.fetch_add(1, std::memory_order_relaxed);
  }
}

std::string PerfEventCache::PerfFile() const {
  std::lock_guard<std::mutex> lock(state_mutex_);
  return perf_file_;
}

void PerfEventCache::Run() {
  std::size_t pending_flush = 0;
  EventBasePtr event;

  while (true) {
    if (event_queue_.WaitDequeue(&event)) {
      WriteEvent(event, &pending_flush);
      continue;
    }
    if (!shutdown_.load(std::memory_order_acquire)) {
      continue;
    }

    // BreakAllWait 会中断等待，但关闭前已经成功进入队列的事件仍应被写出。
    // 此时只使用非阻塞 Dequeue 排空，不再重新进入 WaitDequeue。
    while (event_queue_.Dequeue(&event)) {
      WriteEvent(event, &pending_flush);
    }
    break;
  }

  if (output_.is_open()) {
    output_.flush();
  }
}

void PerfEventCache::WriteEvent(
    const EventBasePtr& event,
    std::size_t* pending_flush) {
  if (event == nullptr || !output_.is_open()) {
    return;
  }
  output_ << event->SerializeToString() << '\n';
  ++(*pending_flush);
  if (*pending_flush >= config_.flush_threshold) {
    output_.flush();
    *pending_flush = 0;
  }
}

void PerfEventCache::Shutdown() {
  std::lock_guard<std::mutex> lock(state_mutex_);
  if (shutdown_.exchange(true, std::memory_order_acq_rel) ||
      !enabled_.exchange(false, std::memory_order_acq_rel)) {
    return;
  }

  event_queue_.BreakAllWait();
  if (io_thread_.joinable()) {
    io_thread_.join();
  }
  if (output_.is_open()) {
    output_.flush();
    output_.close();
  }
}

}  // namespace event
}  // namespace cyber
