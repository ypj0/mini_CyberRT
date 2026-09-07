#pragma once

#ifndef CYBER_SCHEDULER_DATA_PROCESSOR_H_
#define CYBER_SCHEDULER_DATA_PROCESSOR_H_

#include <memory>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "coroutine/task.h"
#include "coroutine/task_context.h"
#include "data/data_visitor.h"
#include "data/data_wait.h"

namespace cyber {
namespace scheduler {

/**
 * @brief 把 DataVisitor 的等待循环封装成一个长期运行协程。
 *
 * 处理器只负责：
 * - 等待数据或停止信号；
 * - 协作停止时返回；
 * - 取到消息后调用用户回调；
 * - 回调抛出的业务异常留给 Task promise 保存。
 *
 * 它不创建线程，也不直接启动任务。调用方把返回的 Task 交给
 * Scheduler::CreateTask 的工厂即可。
 */
template <typename M0, typename Callback>
coroutine::Task<void> RunDataProcessor(
    std::shared_ptr<data::DataVisitor<M0>> visitor,
    std::shared_ptr<coroutine::TaskContext> context,
    Callback callback) {
  if (visitor == nullptr || context == nullptr) {
    throw std::invalid_argument("DataProcessor input cannot be null");
  }

  const std::stop_token stop_token = context->GetStopToken();
  while (!stop_token.stop_requested()) {
    auto message = co_await data::WaitForData(*visitor, context.get());
    if (stop_token.stop_requested()) {
      co_return;
    }
    if (message) {
      callback(*message);
    }
  }
}

template <typename M0, typename M1, typename Callback>
coroutine::Task<void> RunDataProcessor(
    std::shared_ptr<data::DataVisitor<M0, M1>> visitor,
    std::shared_ptr<coroutine::TaskContext> context,
    Callback callback) {
  if (visitor == nullptr || context == nullptr) {
    throw std::invalid_argument("DataProcessor input cannot be null");
  }

  const std::stop_token stop_token = context->GetStopToken();
  while (!stop_token.stop_requested()) {
    auto messages =
        co_await data::WaitForData(*visitor, context.get());
    if (stop_token.stop_requested()) {
      co_return;
    }
    if (messages) {
      auto& [message0, message1] = *messages;
      callback(message0, message1);
    }
  }
}

template <typename M0, typename M1, typename M2, typename Callback>
coroutine::Task<void> RunDataProcessor(
    std::shared_ptr<data::DataVisitor<M0, M1, M2>> visitor,
    std::shared_ptr<coroutine::TaskContext> context,
    Callback callback) {
  if (visitor == nullptr || context == nullptr) {
    throw std::invalid_argument("DataProcessor input cannot be null");
  }

  const std::stop_token stop_token = context->GetStopToken();
  while (!stop_token.stop_requested()) {
    auto messages =
        co_await data::WaitForData(*visitor, context.get());
    if (stop_token.stop_requested()) {
      co_return;
    }
    if (messages) {
      auto& [message0, message1, message2] = *messages;
      callback(message0, message1, message2);
    }
  }
}

template <typename M0, typename M1, typename M2, typename M3,
          typename Callback>
coroutine::Task<void> RunDataProcessor(
    std::shared_ptr<data::DataVisitor<M0, M1, M2, M3>> visitor,
    std::shared_ptr<coroutine::TaskContext> context,
    Callback callback) {
  if (visitor == nullptr || context == nullptr) {
    throw std::invalid_argument("DataProcessor input cannot be null");
  }

  const std::stop_token stop_token = context->GetStopToken();
  while (!stop_token.stop_requested()) {
    auto messages =
        co_await data::WaitForData(*visitor, context.get());
    if (stop_token.stop_requested()) {
      co_return;
    }
    if (messages) {
      auto& [message0, message1, message2, message3] = *messages;
      callback(message0, message1, message2, message3);
    }
  }
}

}  // namespace scheduler
}  // namespace cyber

#endif  // CYBER_SCHEDULER_DATA_PROCESSOR_H_
