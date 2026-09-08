#pragma once

#ifndef CYBER_BLOCKER_BLOCKER_MANAGER_H_
#define CYBER_BLOCKER_BLOCKER_MANAGER_H_

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "blocker/blocker.h"

namespace cyber {
namespace blocker {

/**
 * @brief 按 Channel 名称管理 Blocker 的进程级单例。
 *
 * 同一个 Channel 只对应一个 Blocker。若调用者用不同类型访问同一个 Channel，
 * 动态类型转换会失败并返回 nullptr，避免把两种消息错误地落入同一队列。
 */
class BlockerManager {
 public:
  using BlockerMap =
      std::unordered_map<std::string, std::shared_ptr<BlockerBase>>;

  ~BlockerManager() = default;

  static const std::shared_ptr<BlockerManager>& Instance() {
    static const auto instance =
        std::shared_ptr<BlockerManager>(new BlockerManager());
    return instance;
  }

  template <typename T>
  bool Publish(const std::string& channel_name,
               const typename Blocker<T>::MessagePtr& message) {
    auto blocker =
        GetOrCreateBlocker<T>(BlockerAttr(channel_name));
    if (blocker == nullptr) {
      return false;
    }
    blocker->Publish(message);
    return true;
  }

  template <typename T>
  bool Publish(const std::string& channel_name,
               const typename Blocker<T>::MessageType& message) {
    auto blocker =
        GetOrCreateBlocker<T>(BlockerAttr(channel_name));
    if (blocker == nullptr) {
      return false;
    }
    blocker->Publish(message);
    return true;
  }

  template <typename T>
  bool Subscribe(
      const std::string& channel_name, const std::size_t capacity,
      const std::string& callback_id,
      const typename Blocker<T>::Callback& callback) {
    auto blocker = GetOrCreateBlocker<T>(
        BlockerAttr(capacity, channel_name));
    if (blocker == nullptr) {
      return false;
    }
    return blocker->Subscribe(callback_id, callback);
  }

  template <typename T>
  bool Unsubscribe(const std::string& channel_name,
                   const std::string& callback_id) {
    auto blocker = GetBlocker<T>(channel_name);
    return blocker != nullptr &&
           blocker->Unsubscribe(callback_id);
  }

  template <typename T>
  std::shared_ptr<Blocker<T>> GetBlocker(
      const std::string& channel_name) const {
    std::lock_guard<std::mutex> lock(blocker_mutex_);
    auto it = blockers_.find(channel_name);
    if (it == blockers_.end()) {
      return nullptr;
    }
    return std::dynamic_pointer_cast<Blocker<T>>(it->second);
  }

  template <typename T>
  std::shared_ptr<Blocker<T>> GetOrCreateBlocker(
      const BlockerAttr& attr) {
    if (attr.channel_name.empty()) {
      return nullptr;
    }

    std::lock_guard<std::mutex> lock(blocker_mutex_);
    auto it = blockers_.find(attr.channel_name);
    if (it != blockers_.end()) {
      return std::dynamic_pointer_cast<Blocker<T>>(it->second);
    }

    auto blocker = std::make_shared<Blocker<T>>(attr);
    blockers_.emplace(attr.channel_name, blocker);
    return blocker;
  }

  void Observe() {
    auto blockers = Snapshot();
    for (const auto& blocker : blockers) {
      blocker->Observe();
    }
  }

  void Reset() {
    auto blockers = TakeAll();
    for (const auto& blocker : blockers) {
      blocker->Reset();
    }
  }

  std::size_t Size() const {
    std::lock_guard<std::mutex> lock(blocker_mutex_);
    return blockers_.size();
  }

 private:
  BlockerManager() = default;
  BlockerManager(const BlockerManager&) = delete;
  BlockerManager& operator=(const BlockerManager&) = delete;

  std::vector<std::shared_ptr<BlockerBase>> Snapshot() const {
    std::lock_guard<std::mutex> lock(blocker_mutex_);
    std::vector<std::shared_ptr<BlockerBase>> blockers;
    blockers.reserve(blockers_.size());
    for (const auto& [name, blocker] : blockers_) {
      (void)name;
      blockers.emplace_back(blocker);
    }
    return blockers;
  }

  std::vector<std::shared_ptr<BlockerBase>> TakeAll() {
    std::lock_guard<std::mutex> lock(blocker_mutex_);
    std::vector<std::shared_ptr<BlockerBase>> blockers;
    blockers.reserve(blockers_.size());
    for (auto& [name, blocker] : blockers_) {
      (void)name;
      blockers.emplace_back(std::move(blocker));
    }
    blockers_.clear();
    return blockers;
  }

  mutable std::mutex blocker_mutex_;
  BlockerMap blockers_;
};

}  // namespace blocker
}  // namespace cyber

#endif  // CYBER_BLOCKER_BLOCKER_MANAGER_H_
