#pragma once

#ifndef CYBER_COROUTINE_SYNC_WAIT_H_
#define CYBER_COROUTINE_SYNC_WAIT_H_

#include <stdexcept>
#include <utility>

#include "coroutine/task.h"

namespace cyber {
namespace coroutine {

/**
 * @brief 在当前线程同步驱动一个不需要外部唤醒的 Task。
 *
 * 适合单测和启动阶段的小任务。如果协程挂起在 WaitForData/SleepFor 等需要
 * Executor 的等待点，sync_wait 不会伪造执行线程，而是报告错误。这类任务
 * 应使用 RunTask。
 */
template <typename T>
T SyncWait(Task<T> task) {
  if (!task.Done()) {
    task.Resume();
  }
  if (!task.Done()) {
    throw std::logic_error(
        "sync_wait cannot drive a coroutine waiting for an external event");
  }

  return task.TakeResult();
}

template <>
inline void SyncWait<void>(Task<void> task) {
  if (!task.Done()) {
    task.Resume();
  }
  if (!task.Done()) {
    throw std::logic_error(
        "sync_wait cannot drive a coroutine waiting for an external event");
  }
  task.ThrowIfException();
}

}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_SYNC_WAIT_H_
