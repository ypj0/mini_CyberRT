#pragma once

#ifndef CYBER_TASK_TASK_H_
#define CYBER_TASK_TASK_H_

#include <chrono>
#include <thread>
#include <type_traits>
#include <utility>

#include <unistd.h>

#include "task/task_manager.h"

namespace cyber {

/**
 * @brief 向进程级 TaskManager 提交函数任务，返回可等待结果的 future。
 *
 * 这是 CMW `Async` 接口的 C++20 版本：使用 std::invoke_result_t 支持普通
 * 函数、成员函数指针、lambda 和 move-only 参数，并保留业务异常到
 * future.get() 的传播语义。
 */
template <typename F, typename... Args>
auto Async(F&& function, Args&&... args)
    -> std::future<std::invoke_result_t<F&&, Args&&...>> {
  return TaskManager::Instance()->Enqueue(
      std::forward<F>(function), std::forward<Args>(args)...);
}

/**
 * @brief 主动让出当前 worker 线程。
 *
 * 本项目的 TaskManager 执行普通函数，不是有栈 CRoutine。若需要让出执行权
 * 而不阻塞 worker，应把业务写成 coroutine::Task 并 co_await 可挂起操作。
 */
inline void Yield() { std::this_thread::yield(); }

/**
 * @brief 在普通函数任务中睡眠当前 worker 线程。
 *
 * 该接口会占用一个 TaskManager worker。协程内应使用
 * `co_await cyber::coroutine::SleepFor(duration)`，不要调用本函数。
 */
template <typename Rep, typename Period>
void SleepFor(const std::chrono::duration<Rep, Period>& duration) {
  std::this_thread::sleep_for(duration);
}

/**
 * @brief 以微秒为单位睡眠当前 worker 线程，兼容 CMW task.h 的快捷接口。
 */
inline void USleep(const useconds_t microseconds) {
  std::this_thread::sleep_for(std::chrono::microseconds{microseconds});
}

}  // namespace cyber

#endif  // CYBER_TASK_TASK_H_
