#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <memory>
#include <new>
#include <utility>

#include "base/macros.h"
#include "base/wait_strategy.h"

namespace cyber {
namespace base {

/**
 * @brief 固定容量、多生产者多消费者的环形有界队列。
 *
 * 队列使用三个单调递增的逻辑序号：
 *
 * - head_：最后一个已经消费的序号，消费者读取 head_ + 1。
 * - tail_：下一个生产者预留边界。
 * - commit_：连续发布边界，消费者只能读取 (head_, commit_)。
 *
 * 生产者可以并发预留不同 tail 位置，但 commit 必须按连续序号推进。这样消费者
 * 不会看到其他生产者尚未完成的写入。
 *
 * @tparam T 队列元素类型。
 */
template <typename T>
class BoundedQueue {
 public:
  using value_type = T;
  using size_type = std::uint64_t;

  BoundedQueue() = default;
  BoundedQueue(const BoundedQueue&) = delete;
  BoundedQueue& operator=(const BoundedQueue&) = delete;
  ~BoundedQueue();

  /**
   * @brief 使用默认 SleepWaitStrategy 初始化队列。
   */
  bool Init(std::uint64_t size);

  /**
   * @brief 初始化队列并转移等待策略所有权。
   *
   * @param size 用户可见容量，底层额外分配两个边界槽位。
   * @param strategy 等待策略；传入 nullptr 时使用 SleepWaitStrategy。
   *
   * 初始化必须在任何生产者和消费者启动之前完成。重复调用 Init 会返回 false。
   */
  bool Init(std::uint64_t size, WaitStrategy* strategy);

  /**
   * @brief 非阻塞复制入队。
   *
   * @return true 表示数据已提交；false 表示队列已满或尚未初始化。
   */
  bool Enqueue(const T& element);

  /**
   * @brief 非阻塞移动入队。
   */
  bool Enqueue(T&& element);

  /**
   * @brief 队列满时按照 WaitStrategy 等待后复制入队。
   */
  bool WaitEnqueue(const T& element);

  /**
   * @brief 队列满时按照 WaitStrategy 等待后移动入队。
   */
  bool WaitEnqueue(T&& element);

  /**
   * @brief 非阻塞出队并复制到 element。
   *
   * @return true 表示成功消费一个已提交元素；false 表示暂无可用数据。
   */
  bool Dequeue(T* element);

  /**
   * @brief 队列空时按照 WaitStrategy 等待后出队。
   */
  bool WaitDequeue(T* element);

  /**
   * @brief 返回 tail - head - 1。
   *
   * 多生产者存在在途写入时，该值可能包含已经预留但尚未 commit 的槽位。
   * 消费者可读取数量更准确地表示为 commit - head - 1。
   */
  size_type Size();
  bool Empty();

  /**
   * @brief 替换等待策略。
   *
   * 该函数只能在所有等待线程暂停时调用，否则旧策略对象可能仍被使用。
   */
  void SetWaitStrategy(WaitStrategy* strategy);

  /**
   * @brief 设置退出标志并唤醒所有等待线程。
   *
   * 析构队列之前必须先停止所有外部线程；本方法只负责唤醒等待者。
   */
  void BreakAllWait();

  size_type Head() { return head_.load(std::memory_order_acquire); }
  size_type Tail() { return tail_.load(std::memory_order_acquire); }
  size_type Commit() { return commit_.load(std::memory_order_acquire); }

 private:
  /**
   * @brief 将逻辑序号映射到循环数组物理下标。
   */
  size_type GetIndex(size_type sequence) const;

  bool EnqueueImpl(const T& element);
  bool EnqueueImpl(T&& element);

  alignas(CACHELINE_SIZE) std::atomic<size_type> head_{0};
  alignas(CACHELINE_SIZE) std::atomic<size_type> tail_{1};
  alignas(CACHELINE_SIZE) std::atomic<size_type> commit_{1};

  size_type pool_size_ = 0;
  T* pool_ = nullptr;
  std::unique_ptr<WaitStrategy> wait_strategy_;
  std::atomic<bool> break_all_wait_{false};
  bool initialized_ = false;
};

template <typename T>
BoundedQueue<T>::~BoundedQueue() {
  if (initialized_ && wait_strategy_) {
    BreakAllWait();
  }

  if (pool_ != nullptr) {
    for (size_type i = 0; i < pool_size_; ++i) {
      pool_[i].~T();
    }
    std::free(pool_);
    pool_ = nullptr;
  }
}

template <typename T>
bool BoundedQueue<T>::Init(size_type size) {
  return Init(size, nullptr);
}

template <typename T>
bool BoundedQueue<T>::Init(size_type size, WaitStrategy* strategy) {
  if (initialized_ || pool_ != nullptr) {
    delete strategy;
    return false;
  }

  if (size > std::numeric_limits<size_type>::max() - 2) {
    delete strategy;
    return false;
  }

  std::unique_ptr<WaitStrategy> owned_strategy(
      strategy != nullptr ? strategy : new SleepWaitStrategy());

  // head 和 tail 各需要一个非数据边界槽位，所以底层容量是 size + 2。
  pool_size_ = size + 2;
  pool_ = static_cast<T*>(std::calloc(pool_size_, sizeof(T)));
  if (pool_ == nullptr) {
    pool_size_ = 0;
    return false;
  }

  size_type constructed = 0;
  try {
    for (; constructed < pool_size_; ++constructed) {
      new (&pool_[constructed]) T();
    }
  } catch (...) {
    // calloc 只分配原始存储，构造失败时必须逆序析构已经构造的对象。
    while (constructed > 0) {
      --constructed;
      pool_[constructed].~T();
    }
    std::free(pool_);
    pool_ = nullptr;
    pool_size_ = 0;
    throw;
  }

  head_.store(0, std::memory_order_relaxed);
  tail_.store(1, std::memory_order_relaxed);
  commit_.store(1, std::memory_order_relaxed);
  break_all_wait_.store(false, std::memory_order_relaxed);
  wait_strategy_ = std::move(owned_strategy);
  initialized_ = true;
  return true;
}

template <typename T>
bool BoundedQueue<T>::Enqueue(const T& element) {
  return EnqueueImpl(element);
}

template <typename T>
bool BoundedQueue<T>::Enqueue(T&& element) {
  return EnqueueImpl(std::move(element));
}

template <typename T>
bool BoundedQueue<T>::EnqueueImpl(const T& element) {
  if (!initialized_) {
    return false;
  }

  size_type old_tail = tail_.load(std::memory_order_acquire);
  size_type new_tail = 0;

  while (true) {
    new_tail = old_tail + 1;
    const size_type head = head_.load(std::memory_order_acquire);

    // 比较物理位置，判断生产者下一步是否已经追上消费者。
    if (GetIndex(new_tail) == GetIndex(head)) {
      return false;
    }

    if (tail_.compare_exchange_weak(
            old_tail, new_tail, std::memory_order_acq_rel,
            std::memory_order_relaxed)) {
      break;
    }
  }

  // 注意：这里开始写入后，T 的赋值异常会使 commit 无法连续推进。
  // 工业使用中应尽量选择 nothrow 赋值类型，或引入额外回滚协议。
  pool_[GetIndex(old_tail)] = element;

  size_type old_commit = old_tail;
  std::uint32_t retry_times = 0;

  // commit 只能从 old_tail 连续推进到 new_tail。若前序生产者尚未发布，CAS
  // 会失败，当前生产者必须等待而不能跳过空洞。
  while (!commit_.compare_exchange_weak(
      old_commit, new_tail, std::memory_order_acq_rel,
      std::memory_order_relaxed)) {
    old_commit = old_tail;
    if (++retry_times == 64) {
      cpu_relax();
      retry_times = 0;
    }
  }

  wait_strategy_->NotifyOne();
  return true;
}

template <typename T>
bool BoundedQueue<T>::EnqueueImpl(T&& element) {
  if (!initialized_) {
    return false;
  }

  size_type old_tail = tail_.load(std::memory_order_acquire);
  size_type new_tail = 0;

  while (true) {
    new_tail = old_tail + 1;
    const size_type head = head_.load(std::memory_order_acquire);

    if (GetIndex(new_tail) == GetIndex(head)) {
      return false;
    }

    if (tail_.compare_exchange_weak(
            old_tail, new_tail, std::memory_order_acq_rel,
            std::memory_order_relaxed)) {
      break;
    }
  }

  pool_[GetIndex(old_tail)] = std::move(element);

  size_type old_commit = old_tail;
  std::uint32_t retry_times = 0;
  while (!commit_.compare_exchange_weak(
      old_commit, new_tail, std::memory_order_acq_rel,
      std::memory_order_relaxed)) {
    old_commit = old_tail;
    if (++retry_times == 64) {
      cpu_relax();
      retry_times = 0;
    }
  }

  wait_strategy_->NotifyOne();
  return true;
}

template <typename T>
bool BoundedQueue<T>::WaitEnqueue(const T& element) {
  while (!break_all_wait_.load(std::memory_order_acquire)) {
    if (Enqueue(element)) {
      return true;
    }

    if (!wait_strategy_ || !wait_strategy_->EmptyWait()) {
      return false;
    }
  }
  return false;
}

template <typename T>
bool BoundedQueue<T>::WaitEnqueue(T&& element) {
  while (!break_all_wait_.load(std::memory_order_acquire)) {
    if (Enqueue(std::move(element))) {
      return true;
    }

    if (!wait_strategy_ || !wait_strategy_->EmptyWait()) {
      return false;
    }
  }
  return false;
}

template <typename T>
bool BoundedQueue<T>::Dequeue(T* element) {
  if (!initialized_ || element == nullptr) {
    return false;
  }

  size_type old_head = head_.load(std::memory_order_acquire);
  while (true) {
    const size_type new_head = old_head + 1;

    // commit 是连续发布边界；tail 不能作为消费者可见性判断。
    if (new_head == commit_.load(std::memory_order_acquire)) {
      return false;
    }

    // 先复制到局部对象，CAS 失败时不会污染调用者的输出参数。
    T candidate = pool_[GetIndex(new_head)];

    if (head_.compare_exchange_weak(
            old_head, new_head, std::memory_order_acq_rel,
            std::memory_order_relaxed)) {
      // 若 T 的移动赋值抛异常，元素已经从队列逻辑上消费。
      // 因此调用方应保证输出赋值不抛异常，或使用可恢复的错误处理协议。
      *element = std::move(candidate);

      // Dequeue 释放了空间，必须通知等待空间的生产者。
      if (wait_strategy_) {
        wait_strategy_->NotifyOne();
      }
      return true;
    }
  }
}

template <typename T>
bool BoundedQueue<T>::WaitDequeue(T* element) {
  while (!break_all_wait_.load(std::memory_order_acquire)) {
    if (Dequeue(element)) {
      return true;
    }

    if (!wait_strategy_ || !wait_strategy_->EmptyWait()) {
      return false;
    }
  }
  return false;
}

template <typename T>
typename BoundedQueue<T>::size_type BoundedQueue<T>::Size() {
  if (!initialized_) {
    return 0;
  }

  const size_type head = head_.load(std::memory_order_acquire);
  const size_type tail = tail_.load(std::memory_order_acquire);
  return tail > head ? tail - head - 1 : 0;
}

template <typename T>
bool BoundedQueue<T>::Empty() {
  return Size() == 0;
}

template <typename T>
void BoundedQueue<T>::SetWaitStrategy(WaitStrategy* strategy) {
  if (strategy != nullptr) {
    wait_strategy_.reset(strategy);
  }
}

template <typename T>
void BoundedQueue<T>::BreakAllWait() {
  break_all_wait_.store(true, std::memory_order_release);
  if (wait_strategy_) {
    wait_strategy_->BreakAllWait();
  }
}

template <typename T>
typename BoundedQueue<T>::size_type BoundedQueue<T>::GetIndex(
    size_type sequence) const {
  if (pool_size_ == 0) {
    return 0;
  }
  return sequence % pool_size_;
}

}  // namespace base
}  // namespace cyber
