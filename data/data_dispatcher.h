#pragma once

#ifndef CYBER_DATA_DATA_DISPATCHER_H_
#define CYBER_DATA_DATA_DISPATCHER_H_

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "base/atomic_hash_map.h"
#include "data/channel_buffer.h"
#include "data/data_notifier.h"

namespace cyber {
namespace data {

/**
 * @brief 把某一种消息分发到指定 Channel 下的全部订阅者缓存。
 *
 * DataDispatcher<T> 保存两类信息：
 * - channel_id 到订阅者 CacheBuffer 的映射；
 * - 每个订阅者缓存用 weak_ptr 保存，不允许分发器延长访问者生命周期。
 *
 * 一次 Dispatch 的步骤：
 * 1. 按 channel_id 取得订阅者的弱引用列表；
 * 2. 逐个锁定仍然存活的 CacheBuffer；
 * 3. 锁住该缓存并调用 Fill；
 * 4. 所有缓存写完后，通过 DataNotifier 发出一次通知。
 *
 * DataDispatcher 写的是“已经反序列化好的消息”，不关心消息来自 RTPS、共享
 * 内存还是本地测试。
 */
template <typename T>
class DataDispatcher {
 public:
  using BufferVector =
      std::vector<std::weak_ptr<CacheBuffer<std::shared_ptr<T>>>>;

  ~DataDispatcher() = default;

  static DataDispatcher* Instance(bool create_if_needed = true) {
    static std::atomic<DataDispatcher*> instance{nullptr};
    static std::once_flag instance_once;

    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }

    std::call_once(instance_once, [] {
      auto* created = new (std::nothrow) DataDispatcher();
      instance.store(created, std::memory_order_release);
    });
    return instance.load(std::memory_order_acquire);
  }

  static void CleanUp() noexcept {}

  /**
   * @brief 注册一个订阅者缓存。
   *
   * 通常由 DataVisitor 创建 ChannelBuffer 后调用。DataDispatcher 只保存
   * weak_ptr：访问者销毁后，它的缓存也会释放，分发器不会把订阅者留在内存中。
   */
  void AddBuffer(const ChannelBuffer<T>& channel_buffer) {
    auto buffer = channel_buffer.Buffer();
    if (buffer == nullptr) {
      return;
    }

    std::lock_guard<std::mutex> lock(buffers_map_mutex_);
    BufferVector* buffers = nullptr;
    if (buffers_map_.Get(channel_buffer.channel_id(), &buffers)) {
      buffers->emplace_back(buffer);
      return;
    }

    buffers_map_.Set(channel_buffer.channel_id(),
                     BufferVector{std::weak_ptr<CacheBuffer<std::shared_ptr<T>>>(
                         buffer)});
  }

  /**
   * @brief 移除一个订阅者缓存，并顺带清理已经失效的弱引用。
   *
   * 原版没有移除接口，长期运行且访问者反复创建、销毁时，映射表中的失效弱
   * 引用会一直累积。这里增加对应的反向操作，由 DataVisitor 析构时调用。
   */
  void RemoveBuffer(const ChannelBuffer<T>& channel_buffer) {
    auto buffer = channel_buffer.Buffer();
    if (buffer == nullptr) {
      return;
    }

    std::lock_guard<std::mutex> lock(buffers_map_mutex_);
    BufferVector* buffers = nullptr;
    if (!buffers_map_.Get(channel_buffer.channel_id(), &buffers)) {
      return;
    }

    auto& current = *buffers;
    current.erase(
        std::remove_if(current.begin(), current.end(),
                       [&](const auto& weak_buffer) {
                         auto existing = weak_buffer.lock();
                         return existing == nullptr || existing == buffer;
                       }),
        current.end());
    buffers_map_.Set(channel_buffer.channel_id(), current);
  }

  /**
   * @brief 把消息写入全部订阅者缓存，并在写入完成后通知读取者。
   *
   * 返回 false 的情况：
   * - message 为空；
   * - 该 Channel 没有注册缓存；
   * - 所有缓存都已经因为访问者销毁而失效；
   * - 没有可用的通知回调。
   *
   * 注意：没有通知回调时，只要缓存仍然有效，消息仍会先被写入缓存，这一点
   * 与原版一致；返回值只表示这次调用是否完成了后续通知。
   */
  bool Dispatch(const std::uint64_t channel_id,
                const std::shared_ptr<T>& message) {
    if (message == nullptr) {
      return false;
    }

    BufferVector snapshot;
    {
      std::lock_guard<std::mutex> lock(buffers_map_mutex_);
      BufferVector* buffers = nullptr;
      if (!buffers_map_.Get(channel_id, &buffers)) {
        return false;
      }
      snapshot = *buffers;
    }

    bool delivered = false;
    for (const auto& weak_buffer : snapshot) {
      auto buffer = weak_buffer.lock();
      if (buffer == nullptr) {
        continue;
      }

      delivered = true;
      std::lock_guard<std::mutex> lock(buffer->Mutex());
      buffer->Fill(message);
    }

    if (!delivered || notifier_ == nullptr) {
      return false;
    }
    return notifier_->Notify(channel_id);
  }

 private:
  DataDispatcher() = default;
  DataDispatcher(const DataDispatcher&) = delete;
  DataDispatcher& operator=(const DataDispatcher&) = delete;

  DataNotifier* notifier_ = DataNotifier::Instance();
  std::mutex buffers_map_mutex_;
  base::AtomicHashMap<std::uint64_t, BufferVector> buffers_map_;
};

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_DATA_DISPATCHER_H_
