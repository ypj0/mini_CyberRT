#pragma once

#ifndef CYBER_COROUTINE_RESUME_HANDLE_H_
#define CYBER_COROUTINE_RESUME_HANDLE_H_

#include <coroutine>

namespace cyber {
namespace coroutine {
namespace detail {

/**
 * @brief 协程基础层用来“把恢复动作交给调度器”的抽象接口。
 *
 * Task 本身不决定在哪条线程运行。DataWait、Sleep 等 awaitable 只拿到
 * ResumeHandle，并通过 ScheduleResume() 请求调度一次恢复。
 *
 * ResumeHandle 由 TaskRunner 实现。异步等待对象只保存它的 weak_ptr，
 * 因此一个无人持有的任务不会因为等待回调而泄漏。
 */
class ResumeHandle {
 public:
  virtual ~ResumeHandle() = default;
  virtual void ScheduleResume(std::coroutine_handle<> handle) = 0;
};

}  // namespace detail
}  // namespace coroutine
}  // namespace cyber

#endif  // CYBER_COROUTINE_RESUME_HANDLE_H_
