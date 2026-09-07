#pragma once

#ifndef CYBER_DATA_DATA_NOTIFIER_H_
#define CYBER_DATA_DATA_NOTIFIER_H_

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include "base/atomic_hash_map.h"

namespace cyber {
namespace data {

/**
 * @brief 一个订阅者的数据到达通知对象。
 *
 * Notifier 只保存唤醒回调，不保存消息。后续组件层会把自己的唤醒逻辑注册到
 * callback 中；数据仍然由订阅者通过 ChannelBuffer 从 CacheBuffer 读取。
 */
struct Notifier {
  std::function<void()> callback;

  /**
   * @brief 线程安全地替换通知回调。
   *
   * 直接给 callback 赋值仍兼容原版代码，但并发 Notify 时必须使用本方法。
   */
  void SetCallback(std::function<void()> value) {
    std::lock_guard<std::mutex> lock(callback_mutex);
    callback = std::move(value);
  }

  /**
   * @brief 递增通知代次并执行当前回调。
   *
   * 代次先递增，再执行回调。协程等待者可以先注册回调，再比较代次，从而
   * 发现“注册前通知已经发生”的丢失唤醒窗口。
   */
  void Emit() {
    generation.fetch_add(1, std::memory_order_release);

    std::function<void()> current_callback;
    {
      std::lock_guard<std::mutex> lock(callback_mutex);
      current_callback = callback;
    }
    if (current_callback) {
      current_callback();
    }
  }

  std::uint64_t Generation() const noexcept {
    return generation.load(std::memory_order_acquire);
  }

  std::atomic<std::uint64_t> generation{0};
  std::mutex callback_mutex;
};

/**
 * @brief 根据 channel_id 管理一组订阅者通知回调。
 *
 * DataNotifier 把“通知”和“数据”分开：
 * - DataDispatcher 负责把消息写进所有缓存；
 * - DataNotifier 只负责告诉对应 Channel 的订阅者可以读取了。
 *
 * 通知过程在锁外执行回调，因此回调中可以继续注册或移除通知器，不会造成
 * 死锁。注册、移除和获取待通知列表则由同一把互斥锁保护。
 */
class DataNotifier {
 public:
  using NotifyVector = std::vector<std::shared_ptr<Notifier>>;

  ~DataNotifier() = default;

  /**
   * @brief 获取进程内唯一的通知器。
   *
   * 保留原版 Instance(bool) 和 CleanUp() 接口。实例创建使用 call_once，
   * 指针发布使用 release/acquire，避免首次并发调用时读取半构造对象。
   */
  static DataNotifier* Instance(bool create_if_needed = true) {
    static std::atomic<DataNotifier*> instance{nullptr};
    static std::once_flag instance_once;

    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }

    std::call_once(instance_once, [] {
      auto* created = new (std::nothrow) DataNotifier();
      instance.store(created, std::memory_order_release);
    });
    return instance.load(std::memory_order_acquire);
  }

  static void CleanUp() noexcept {
    // 与原版保持一致：通知器随进程退出回收。通知器没有 Shutdown 行为。
  }

  void AddNotifier(std::uint64_t channel_id,
                   const std::shared_ptr<Notifier>& notifier) {
    if (notifier == nullptr) {
      return;
    }

    std::lock_guard<std::mutex> lock(notifies_map_mutex_);
    NotifyVector* notifiers = nullptr;
    if (notifies_map_.Get(channel_id, &notifiers)) {
      notifiers->emplace_back(notifier);
      return;
    }

    notifies_map_.Set(channel_id, NotifyVector{notifier});
  }

  /**
   * @brief 移除某个订阅者注册的通知对象。
   *
   * 原版没有移除接口，通知器会一直保存在单例中。这里增加该能力，让
   * DataVisitor 销毁时可以释放自己的 Notifier，避免保留已经失去所有者的
   * 回调对象。
   */
  void RemoveNotifier(std::uint64_t channel_id,
                      const std::shared_ptr<Notifier>& notifier) {
    if (notifier == nullptr) {
      return;
    }

    std::lock_guard<std::mutex> lock(notifies_map_mutex_);
    NotifyVector* notifiers = nullptr;
    if (!notifies_map_.Get(channel_id, &notifiers)) {
      return;
    }

    auto& current = *notifiers;
    current.erase(
        std::remove(current.begin(), current.end(), notifier),
        current.end());
    notifies_map_.Set(channel_id, current);
  }

  /**
   * @brief 通知指定 Channel 的全部订阅者。
   *
   * 先复制一份 shared_ptr 列表，再释放互斥锁执行回调。这样一次 Notify 不会被
   * 并发 Add/Remove 修改 vector 打断，也允许回调内部再次操作通知器。
   */
  bool Notify(const std::uint64_t channel_id) {
    NotifyVector snapshot;
    {
      std::lock_guard<std::mutex> lock(notifies_map_mutex_);
      NotifyVector* notifiers = nullptr;
      if (!notifies_map_.Get(channel_id, &notifiers)) {
        return false;
      }
      snapshot = *notifiers;
    }

    if (snapshot.empty()) {
      return false;
    }

    for (const auto& notifier : snapshot) {
      if (notifier != nullptr) {
        notifier->Emit();
      }
    }
    return true;
  }

 private:
  DataNotifier() = default;
  DataNotifier(const DataNotifier&) = delete;
  DataNotifier& operator=(const DataNotifier&) = delete;

  std::mutex notifies_map_mutex_;
  base::AtomicHashMap<std::uint64_t, NotifyVector> notifies_map_;
};

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_DATA_NOTIFIER_H_
