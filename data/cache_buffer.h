#pragma once

#ifndef CYBER_DATA_CACHE_BUFFER_H_
#define CYBER_DATA_CACHE_BUFFER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace cyber {
namespace data {

/**
 * @brief 保存“最近 N 个值”的固定容量环形缓存。
 *
 * CacheBuffer 与 BoundedQueue 的目标不同：
 * - BoundedQueue 用于生产者等待、消费者取走并删除的 FIFO 场景；
 * - CacheBuffer 不删除历史数据，只保留最近 N 条，写满后覆盖最旧的一条。
 *
 * 这个类只负责存储，不负责通知消费者。CacheBuffer 自身也不自动加锁；需要
 * 多线程访问时，调用者必须使用 Mutex() 返回的同一把锁把 Fill 和读取操作
 * 保护起来。这样设计是为了让 ChannelBuffer 和后续的数据分发器能够一次锁定
 * 多个相关操作，避免每调用一个接口就加锁、解锁。
 *
 * 索引规则与原版 CyberRT 保持一致：
 * - 用户配置容量为 N，实际分配 N + 1 个槽位；
 * - 下标从 1 开始，0 不保存有效数据；
 * - Tail() 表示最新数据的逻辑下标；
 * - Head() 表示最旧有效数据的逻辑下标；
 * - 逻辑下标持续递增，通过下标对物理容量取模得到槽位。
 */
template <typename T>
class CacheBuffer {
 public:
  using value_type = T;
  using size_type = std::size_t;
  using FusionCallback = std::function<void(const T&)>;

  /**
   * @brief 创建最多保存 size 个值的缓存。
   *
   * size 是逻辑容量 N，Capacity() 返回物理槽位数 N + 1。额外的槽位用于保留
   * 原版 CyberRT 的下标编号方式，并使逻辑下标与物理槽位一一取模映射。
   */
  explicit CacheBuffer(std::uint64_t size) {
    constexpr auto max_slots =
        static_cast<std::uint64_t>(std::numeric_limits<size_type>::max());
    if (size > max_slots - 1U) {
      throw std::length_error("CacheBuffer size is too large");
    }

    capacity_ = static_cast<size_type>(size) + 1U;
    buffer_.resize(capacity_);
  }

  /**
   * @brief 深拷贝缓存内容和状态。
   *
   * 复制期间会锁住源对象的 Mutex()。调用者仍需保证其他线程遵守同一把锁，
   * 因为 CacheBuffer 的普通 Fill/读取操作不会自行加锁。
   */
  CacheBuffer(const CacheBuffer& rhs) {
    std::lock_guard<std::mutex> lock(rhs.mutex_);
    head_ = rhs.head_;
    tail_ = rhs.tail_;
    capacity_ = rhs.capacity_;
    buffer_ = rhs.buffer_;
    fusion_callback_ = rhs.fusion_callback_;
  }

  // 赋值无法安全地替换一个可能已经被其他对象共享的缓冲区，故保持原版禁用
  // 语义。由于定义了拷贝构造且析构不可平凡移动，std::move 仍会走拷贝构造，
  // 这恰好兼容原版测试中的 CacheBuffer(std::move(buffer)) 写法。
  CacheBuffer& operator=(const CacheBuffer&) = delete;

  /**
   * @brief 通过逻辑下标访问对应槽位。
   *
   * 下标会自动对物理容量取模，所以任意 uint64 下标都会落到已分配槽位。
   * 该方法不验证下标是否处于 [Head(), Tail()] 有效范围。
   */
  T& operator[](const std::uint64_t pos) {
    return buffer_[GetIndex(pos)];
  }

  const T& at(const std::uint64_t pos) const {
    return buffer_[GetIndex(pos)];
  }

  std::uint64_t Head() const noexcept { return head_ + 1U; }
  std::uint64_t Tail() const noexcept { return tail_; }
  std::uint64_t Size() const noexcept { return tail_ - head_; }

  /**
   * @brief 返回最旧/最新有效元素。
   *
   * Front() 和 Back() 都要求缓存非空；空缓存没有有效元素，以返回引用作为
   * 接口本身就是调用者的前置条件。
   */
  const T& Front() const { return buffer_[GetIndex(head_ + 1U)]; }
  const T& Back() const { return buffer_[GetIndex(tail_)]; }

  bool Empty() const noexcept { return head_ == tail_; }
  bool Full() const noexcept { return Size() == capacity_ - 1U; }

  /**
   * @brief 返回物理容量，即用户配置容量加 1。
   *
   * 原版 CyberRT 将这个值命名为 Capacity()，部分调用方会通过
   * Capacity() - 1 还原配置容量，因此这里不能擅自改成逻辑容量。
   */
  std::uint64_t Capacity() const noexcept {
    return static_cast<std::uint64_t>(capacity_);
  }

  /**
   * @brief 设置融合回调。
   *
   * 设置回调后，Fill() 不再把值写入环形缓存，而是把值交给回调。原版
   * AllLatest 利用该入口把多个 Channel 的值融合成一条新消息。本类只保存
   * 回调，不认识融合模块，因此不会产生反向依赖。
   *
   * 当前实现不做内部加锁，调用者应在使用 Fill 的同一把锁下设置回调。
   */
  void SetFusionCallback(const FusionCallback& callback) {
    fusion_callback_ = callback;
  }

  /**
   * @brief 写入一个值；缓存已满时覆盖最旧值。
   *
   * 配置容量为 0 时，缓存永远没有可保存的元素，Fill 直接返回。
   */
  void Fill(const T& value) {
    if (fusion_callback_) {
      fusion_callback_(value);
      return;
    }

    // capacity_ 等于 1 说明逻辑容量为 0。此时没有可保存的位置，直接返回，
    // 避免 Empty() 变成 false 后读取到未构造槽位。
    if (capacity_ == 1U) {
      return;
    }

    if (Full()) {
      // 满了以后，旧 head_ 指向的位置正好作为下一条新数据的物理槽位。
      // 先覆盖和推进两个逻辑下标，最终有效区间为
      // [Head() == head_ + 1, Tail() == tail_]。
      buffer_[GetIndex(head_)] = value;
      ++head_;
      ++tail_;
      return;
    }

    // 未满时，逻辑下标从 1 开始，因此第一个元素写入 tail_ + 1。
    buffer_[GetIndex(tail_ + 1U)] = value;
    ++tail_;
  }

  std::mutex& Mutex() noexcept { return mutex_; }
  const std::mutex& Mutex() const noexcept { return mutex_; }

 private:
  std::uint64_t GetIndex(const std::uint64_t pos) const noexcept {
    return pos % static_cast<std::uint64_t>(capacity_);
  }

  // head_ 是“最旧有效下标减 1”，tail_ 是最新有效下标。不对 head_/tail_ 做
  // 取模，因此比较 Size()、判断覆盖时不需要处理环回歧义。
  std::uint64_t head_ = 0;
  std::uint64_t tail_ = 0;
  size_type capacity_ = 0;
  std::vector<T> buffer_;
  mutable std::mutex mutex_;
  FusionCallback fusion_callback_;
};

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_CACHE_BUFFER_H_
