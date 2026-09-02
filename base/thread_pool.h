#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/bounded_queue.h"
#include "base/wait_strategy.h"

namespace cyber {
namespace base {

/**
 * @brief 固定线程数、固定任务队列上限的实时线程池。
 *
 * 本实现保持 CyberRT 原版 ThreadPool 的公开接口和失败语义：
 *
 * - 任务队列使用 CyberRT 自研 BoundedQueue。
 * - 队列满时直接丢弃新任务，不以等待或抛异常阻塞调用者。
 * - 线程池停止后提交任务会返回无效 future。
 * - 析构时停止等待并 join worker，不保证执行完队列中的剩余任务。
 *
 * 这种方式优先保证确定性和低延迟，适合任务数据允许丢弃的实时路径。
 *
 * 任务结果和异常仍使用 packaged_task + future，因此调用者在使用 future 前
 * 应先检查 future.valid()。
 */
class ThreadPool {
 public:
  /**
   * @brief 构造函数。
   *
   * 与原版一致，thread_num 或 max_task_num 为 0 时不会主动抛出参数异常；
   * 此时线程池没有处理能力或任务队列没有容量，提交任务会返回无效 future。
   */
  explicit ThreadPool(std::size_t thread_num,
                      std::size_t max_task_num = 1000);

  /**
   * @brief 尝试提交一个任务并返回 future。
   *
   * 以下情况不会抛异常，而是返回 std::future<ReturnType>()：
   * - 线程池正在停止或已经停止。
   * - BoundedQueue 已满。
   *
   * 调用者应执行：
   *
   * if (future.valid()) {
   *   future.get();
   * }
   */
  template <typename F, typename... Args>
  auto Enqueue(F&& function, Args&&... args)
      -> std::future<std::invoke_result_t<F&&, Args&&...>>;

  /**
   * @brief 停止接收任务，唤醒所有 worker，并 join 线程。
   *
   * 正在执行的任务会运行到结束；尚未出队的任务允许被丢弃。这样避免析构
   * 因为任务积压或长耗时任务无期限等待整个队列排空。
   */
  ~ThreadPool();

  ThreadPool(const ThreadPool&) = delete;
  ThreadPool& operator=(const ThreadPool&) = delete;
  ThreadPool(ThreadPool&&) = delete;
  ThreadPool& operator=(ThreadPool&&) = delete;

 private:
  /**
   * @brief worker 主循环。
   *
   * worker 阻塞等待 BoundedQueue 中的任务。线程池停止时 BreakAllWait 会让
   * WaitDequeue 返回 false，worker 随即退出。
   */
  void WorkerLoop();

  std::vector<std::thread> workers_;
  BoundedQueue<std::function<void()>> task_queue_;

  // 保护 stop 检查与任务入队的原子性，避免析构过程中再接收新任务。
  mutable std::mutex state_mutex_;
  std::atomic<bool> stopping_{false};
};

inline ThreadPool::ThreadPool(std::size_t thread_num,
                              std::size_t max_task_num) {
  if (!task_queue_.Init(max_task_num, new BlockWaitStrategy())) {
    // 与原版一致，只有底层队列初始化失败才抛出构造异常。
    throw std::runtime_error("ThreadPool task queue initialization failed");
  }

  workers_.reserve(thread_num);
  try {
    for (std::size_t i = 0; i < thread_num; ++i) {
      workers_.emplace_back([this] { WorkerLoop(); });
    }
  } catch (...) {
    // 构造函数抛出时析构函数不会执行，必须手动停止并 join 已创建线程。
    {
      std::lock_guard<std::mutex> lock(state_mutex_);
      stopping_.store(true, std::memory_order_release);
    }
    task_queue_.BreakAllWait();
    for (auto& worker : workers_) {
      if (worker.joinable()) {
        worker.join();
      }
    }
    throw;
  }
}

template <typename F, typename... Args>
auto ThreadPool::Enqueue(F&& function, Args&&... args)
    -> std::future<std::invoke_result_t<F&&, Args&&...>> {
  using ReturnType = std::invoke_result_t<F&&, Args&&...>;

  // 快速拒绝：停止后不进行 packaged_task 和 tuple 分配，减少关闭路径开销。
  if (stopping_.load(std::memory_order_acquire)) {
    return std::future<ReturnType>();
  }

  // packaged_task 是 move-only；std::function 要求任务可拷贝。用 shared_ptr
  // 保存唯一任务对象，队列中的 lambda 只捕获可复制的智能指针。
  auto bound = std::make_tuple(
      std::forward<F>(function), std::forward<Args>(args)...);
  auto task = std::make_shared<std::packaged_task<ReturnType()>>(
      [bound = std::move(bound)]() mutable -> ReturnType {
        return std::apply(
            [](auto&& fn, auto&&... captured_args) -> ReturnType {
              return std::invoke(
                  std::move(fn), std::move(captured_args)...);
            },
            std::move(bound));
      });

  std::future<ReturnType> future = task->get_future();

  {
    std::lock_guard<std::mutex> lock(state_mutex_);

    // 与析构函数使用同一把锁，确保以下两种情况之一：
    // - 当前任务成功入队，随后析构可以立即停止；
    // - 析构先完成 stop，当前任务被拒绝。
    if (stopping_.load(std::memory_order_relaxed)) {
      return std::future<ReturnType>();
    }

    // 实时路径不阻塞、不抛异常。队列满表示任务被主动丢弃。
    if (!task_queue_.Enqueue([task]() { (*task)(); })) {
      return std::future<ReturnType>();
    }
  }

  // BoundedQueue::Enqueue 已经通过 WaitStrategy 通知一个 worker。
  return future;
}

inline ThreadPool::~ThreadPool() {
  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    stopping_.store(true, std::memory_order_release);
  }

  // BreakAllWait 让阻塞在 WaitDequeue 的 worker 立即返回。尚未出队的任务
  // 不要求执行，符合原版“数据可丢弃、关闭优先”的实时策略。
  task_queue_.BreakAllWait();

  for (auto& worker : workers_) {
    if (worker.joinable()) {
      worker.join();
    }
  }
}

inline void ThreadPool::WorkerLoop() {
  std::function<void()> task;

  while (!stopping_.load(std::memory_order_acquire)) {
    if (!task_queue_.WaitDequeue(&task)) {
      break;
    }

    try {
      task();
    } catch (...) {
      // packaged_task 会捕获用户任务异常并写入 future。这里只做最终兜底，
      // 防止意外异常逃出 worker 线程并触发 std::terminate。
    }
  }
}

}  // namespace base
}  // namespace cyber
