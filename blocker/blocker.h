#pragma once

#ifndef CYBER_BLOCKER_BLOCKER_H_
#define CYBER_BLOCKER_BLOCKER_H_

#include <cstddef>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace cyber {
namespace blocker {

/**
 * @brief 所有类型 Blocker 的公共管理接口。
 */
class BlockerBase {
 public:
  virtual ~BlockerBase() = default;

  virtual void Reset() = 0;
  virtual void ClearObserved() = 0;
  virtual void ClearPublished() = 0;
  virtual void Observe() = 0;
  virtual bool IsObservedEmpty() const = 0;
  virtual bool IsPublishedEmpty() const = 0;
  virtual bool Unsubscribe(const std::string& callback_id) = 0;
  virtual std::size_t capacity() const = 0;
  virtual void set_capacity(std::size_t capacity) = 0;
  virtual const std::string& channel_name() const = 0;
};

struct BlockerAttr {
  BlockerAttr() = default;
  explicit BlockerAttr(const std::string& channel)
      : capacity(10), channel_name(channel) {}
  BlockerAttr(std::size_t cap, const std::string& channel)
      : capacity(cap), channel_name(channel) {}

  std::size_t capacity = 10;
  std::string channel_name;
};

/**
 * @brief CMW 风格的最近消息容器，支持发布队列、观察队列和回调订阅。
 *
 * 它和 CacheBuffer 的职责不同：
 * - Blocker 同时保存 published 和 observed 两份最近消息窗口；
 * - Publish 只更新 published，并立即触发订阅回调；
 * - Observe 把 published 复制到 observed，供拉取模式读取。
 *
 * 队列头部是最新消息，尾部是最旧消息，这与 CMW 原有行为一致。
 */
template <typename T>
class Blocker : public BlockerBase {
 public:
  using MessageType = T;
  using MessagePtr = std::shared_ptr<T>;
  using MessageQueue = std::list<MessagePtr>;
  using Callback = std::function<void(const MessagePtr&)>;
  using CallbackMap = std::unordered_map<std::string, Callback>;
  using Iterator = typename MessageQueue::const_iterator;

  explicit Blocker(const BlockerAttr& attr) : attr_(attr) {}
  ~Blocker() override = default;

  Blocker(const Blocker&) = delete;
  Blocker& operator=(const Blocker&) = delete;

  void Publish(const MessageType& message) {
    Publish(std::make_shared<MessageType>(message));
  }

  /**
   * @brief 写入最近消息，并通知当前回调订阅者。
   *
   * 回调表在锁内复制，在锁外执行。因此回调中调用 Subscribe/Unsubscribe
   * 不会和 Notify 的锁形成死锁，也允许回调修改订阅关系。
   */
  void Publish(const MessagePtr& message) {
    if (message == nullptr) {
      return;
    }

    Enqueue(message);

    CallbackMap callbacks;
    {
      std::lock_guard<std::mutex> lock(callback_mutex_);
      callbacks = published_callbacks_;
    }

    for (const auto& [id, callback] : callbacks) {
      (void)id;
      if (callback) {
        callback(message);
      }
    }
  }

  void Reset() override {
    {
      std::lock_guard<std::mutex> lock(message_mutex_);
      published_messages_.clear();
      observed_messages_.clear();
    }
    std::lock_guard<std::mutex> lock(callback_mutex_);
    published_callbacks_.clear();
  }

  void ClearObserved() override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    observed_messages_.clear();
  }

  void ClearPublished() override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    published_messages_.clear();
  }

  void Observe() override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    observed_messages_ = published_messages_;
  }

  bool IsObservedEmpty() const override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return observed_messages_.empty();
  }

  bool IsPublishedEmpty() const override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return published_messages_.empty();
  }

  bool Subscribe(const std::string& callback_id, const Callback& callback) {
    if (callback_id.empty() || !callback) {
      return false;
    }

    std::lock_guard<std::mutex> lock(callback_mutex_);
    return published_callbacks_.emplace(callback_id, callback).second;
  }

  bool Unsubscribe(const std::string& callback_id) override {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    return published_callbacks_.erase(callback_id) != 0;
  }

  const MessageType& GetLatestObserved() const {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return observed_messages_.empty() ? dummy_message_
                                      : *observed_messages_.front();
  }

  const MessagePtr GetLatestObservedPtr() const {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return observed_messages_.empty() ? nullptr
                                      : observed_messages_.front();
  }

  const MessagePtr GetOldestObservedPtr() const {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return observed_messages_.empty() ? nullptr : observed_messages_.back();
  }

  const MessagePtr GetLatestPublishedPtr() const {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return published_messages_.empty() ? nullptr
                                       : published_messages_.front();
  }

  // 保留 CMW 的迭代器接口。遍历前调用方应保证没有并发 Publish/Observe。
  Iterator ObservedBegin() const { return observed_messages_.begin(); }
  Iterator ObservedEnd() const { return observed_messages_.end(); }

  std::size_t capacity() const override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    return attr_.capacity;
  }

  void set_capacity(std::size_t capacity) override {
    std::lock_guard<std::mutex> lock(message_mutex_);
    attr_.capacity = capacity;
    TrimToCapacity(published_messages_);
    // 观察队列代表已经提交给拉取者的一帧历史；保留原版语义，只在容量真正
    // 改变 published 队列时裁剪 published，不对 observed 做隐式删减。
  }

  const std::string& channel_name() const override {
    return attr_.channel_name;
  }

 private:
  void Enqueue(const MessagePtr& message) {
    std::lock_guard<std::mutex> lock(message_mutex_);
    if (attr_.capacity == 0) {
      return;
    }

    published_messages_.push_front(message);
    TrimToCapacity(published_messages_);
  }

  void TrimToCapacity(MessageQueue& queue) {
    while (queue.size() > attr_.capacity) {
      queue.pop_back();
    }
  }

  BlockerAttr attr_;
  MessageQueue observed_messages_;
  MessageQueue published_messages_;
  mutable std::mutex message_mutex_;

  CallbackMap published_callbacks_;
  mutable std::mutex callback_mutex_;
  MessageType dummy_message_;
};

}  // namespace blocker
}  // namespace cyber

#endif  // CYBER_BLOCKER_BLOCKER_H_
