#pragma once

#ifndef CYBER_DATA_DATA_VISITOR_BASE_H_
#define CYBER_DATA_DATA_VISITOR_BASE_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

#include "data/data_notifier.h"

namespace cyber {
namespace data {

/**
 * @brief DataVisitor 共用的通知器和读取进度。
 *
 * next_msg_index_ 表示当前订阅者的读取进度。它属于访问者，不属于
 * ChannelBuffer。访问者抓到数据并确认处理成功后，由 DataVisitor::TryFetch
 * 推进该进度。
 */
class DataVisitorBase {
 public:
  virtual ~DataVisitorBase() = default;

  /**
   * @brief 注册收到“有新数据”通知时执行的回调。
   *
   * 回调只负责唤醒或投递处理任务，不应该在回调中忽略 DataVisitor 尝试读取。
   * 通知到达时，消息已经由 DataDispatcher 写入对应缓存。
   */
  void RegisterNotifyCallback(std::function<void()>&& callback) {
    notifier_->SetCallback(std::move(callback));
  }

  std::uint64_t NotificationGeneration() const noexcept {
    return notifier_->Generation();
  }

 protected:
  DataVisitorBase() : notifier_(std::make_shared<Notifier>()) {}
  DataVisitorBase(const DataVisitorBase&) = delete;
  DataVisitorBase& operator=(const DataVisitorBase&) = delete;

  std::uint64_t next_msg_index_ = 0;
  DataNotifier* data_notifier_ = DataNotifier::Instance();
  std::shared_ptr<Notifier> notifier_;
};

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_DATA_VISITOR_BASE_H_
