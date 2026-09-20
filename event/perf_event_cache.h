#pragma once

#ifndef CYBER_EVENT_PERF_EVENT_CACHE_H_
#define CYBER_EVENT_PERF_EVENT_CACHE_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "base/bounded_queue.h"
#include "event/perf_event.h"

namespace cyber {
namespace event {

struct PerfEventConfig {
  bool enabled = false;
  std::string file_path = "cyber_perf.data";
  std::uint64_t queue_size = 8192;
  std::size_t flush_threshold = 512;
};

/**
 * @brief 通过后台线程异步写出的性能事件缓存。
 *
 * 业务线程只做非阻塞 Enqueue。队列满时丢弃新事件并增加 dropped_events，
 * 不让性能采集反过来阻塞传输路径。关闭时会优先排空已经入队的事件，再刷盘
 * 关闭文件。
 *
 * 默认实例关闭。可以通过 PerfEventConfig 显式构造独立实例，也可以在第一次
 * 使用进程级实例前调用 Configure，或设置 CYBER_PERF_ENABLE=1 和环境变量
 * CYBER_PERF_FILE 选择输出文件。
 */
class PerfEventCache {
 public:
  using EventBasePtr = std::shared_ptr<EventBase>;

  explicit PerfEventCache(PerfEventConfig config = {});
  ~PerfEventCache();

  PerfEventCache(const PerfEventCache&) = delete;
  PerfEventCache& operator=(const PerfEventCache&) = delete;

  static PerfEventCache* Instance(bool create_if_needed = true);
  static bool Configure(const PerfEventConfig& config);
  static void CleanUp();

  void AddTransportEvent(TransPerf event_id,
                         std::uint64_t channel_id,
                         std::uint64_t msg_seq,
                         std::uint64_t stamp = 0,
                         const std::string& adder = "-");

  void AddSchedEvent(int event_id,
                     std::uint64_t coroutine_id,
                     int coroutine_state,
                     int processor_id,
                     std::uint64_t stamp = 0);

  std::string PerfFile() const;
  void Shutdown();

  bool enabled() const noexcept {
    return enabled_.load(std::memory_order_acquire);
  }
  std::uint64_t DroppedEvents() const noexcept {
    return dropped_events_.load(std::memory_order_relaxed);
  }

 private:
  bool Start(const PerfEventConfig& config);
  void Run();
  void WriteEvent(const EventBasePtr& event, std::size_t* pending_flush);

  PerfEventConfig config_;
  mutable std::mutex state_mutex_;
  bool initialized_ = false;
  std::atomic<bool> enabled_{false};
  std::atomic<bool> shutdown_{false};
  std::atomic<std::uint64_t> dropped_events_{0};
  base::BoundedQueue<EventBasePtr> event_queue_;
  std::ofstream output_;
  std::string perf_file_;
  std::thread io_thread_;
};

}  // namespace event
}  // namespace cyber

#endif  // CYBER_EVENT_PERF_EVENT_CACHE_H_
