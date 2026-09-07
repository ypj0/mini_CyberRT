# C++20 栈无关协程运行框架

这一部分用于替换原版 CyberRT 中有栈的 `CRoutine + Yield()` 模型。

项目现在直接使用 C++20 语言级协程，不依赖 `ucontext`、Boost.Asio 或其他协程封装库。标准库只提供低层机制，所以项目实现了必要的 `Task`、`TaskRunner`、`Executor`、数据等待和定时等待。

## 为什么不使用 ucontext

原版 CyberRT 的 `CRoutine::Yield()` 可以在普通函数内部直接暂停整个调用栈。它依赖有栈协程：每个任务都有一块独立栈，切换时保存栈和寄存器。

C++20 协程是无栈协程。挂起时不会保留普通函数调用栈，local 变量放到编译器生成的协程帧中，通过 `co_await` 主动挂起，通过 `coroutine_handle::resume()` 恢复。

因此这两套模型不混用：

```text
原版：CRoutine + 独立栈 + 上下文切换 + Yield()
现在：Task + 协程帧 + co_await + coroutine_handle::resume()
```

无栈模型省去了用户栈和寄存器上下文切换。代价是挂起点必须在源码中显式写成 `co_await`，不能透明兼容静态 `Yield()` 接口。

## 整体框架

![C++20 协程运行框架](assets/coroutine-runtime.svg)

运行路径分成两层。

第一层管理任务：`Task<T>` 拥有协程帧和结果，`TaskRunner` 拥有根任务，`Executor` 决定在哪条线程恢复。

第二层管理等待：数据等待由 `DataNotifier` 触发，定时等待由 `TimerService` 触发。触发源只请求恢复，不在通知线程中直接执行业务。

## std::coroutine 提供了什么

C++20 只规定协程语法和基础类型：

- `co_await`、`co_yield`、`co_return`
- `coroutine_handle`
- `suspend_always`、`suspend_never`
- `coroutine_traits`
- `promise_type` 约定

标准库没有提供：

- 通用 `Task<T>`
- 线程池或 Executor
- 数据事件和条件等待
- 定时器
- 取消令牌
- `when_all`、`when_any`

这些需要框架自己定义，或者依赖第三方库。本项目只实现 CyberRT 数据链路需要的部分。

## Task 负责什么

[task.h](../coroutine/task.h) 中的 `Task<T>` 是懒启动协程：

```text
创建 Task
→ 停在 initial_suspend，函数体还没有执行
→ 第一次 resume 开始执行
→ 遇到 co_await 挂起并返回调用者
→ 上一次等待满足后再次 resume
→ co_return 后停在 final_suspend
→ 所有者销毁协程帧
```

`Task` 只做四件事：

1. 保存协程句柄的所有权。
2. 保存返回值。
3. 保存未处理异常，并在读取结果时重新抛出。
4. 支持 `co_await another_task` 的对称转移。

嵌套 `co_await` 不需要额外经过线程池。内层 Task 到 `final_suspend` 时直接返回外层句柄，恢复外层协程。

`Task` 是单次执行对象，不复制、不共享，也不能从两个线程同时 Resume。

## 为什么还需要 TaskRunner

`Task` 只管一个协程帧，不负责线程调度，也不知道应该在哪条线程执行。

[task_runner.h](../coroutine/task_runner.h) 中的 `TaskRunner` 是根任务的外部所有者：

```text
RunTask(task, executor)
→ 创建 TaskRunner
→ 把 Task 交给 TaskRunner 持有
→ 把弱引用交给 Task 的 promise
→ 向 Executor 投递第一次恢复
```

TaskRunner 解决两个问题。

第一，协程挂起后，协程帧必须继续存在。调用者保留 RunTask 返回的 `shared_ptr<TaskRunner<T>>`，TaskRunner 一直拥有 Task，直到任务结束或调用者主动释放。

第二，同一协程可能同时收到多个恢复请求。例如数据连续到达、通知重复触发时，如果每次都直接 `resume()`，两个线程可能同时进入同一个协程。TaskRunner 用 `scheduled` 和 `pending` 状态保证：

- 同一时刻最多只有一个恢复任务在 Executor 上运行。
- 恢复期间收到的新请求先记录到 pending。
- 本次恢复返回后，如果协程还没有结束，再安排下一次恢复。

通知器和定时器只保存 TaskRunner 的弱引用。这样等待中的回调不会反过来延长已经无人持有的任务。

TaskRunner 虽然拥有根 Task，但恢复函数接收的是“当前实际挂起的 `coroutine_handle`”。原因是根 Task `co_await` 子 Task 后，根协程会等待子协程完成，真正停在 DataWait 或 Sleep 上的可能是子协程。通知必须恢复子协程句柄；子协程结束后，再通过 `final_suspend` 对称转移回根协程。

## Executor 负责什么

[executor.h](../coroutine/executor.h) 定义统一接口：

```text
Post(task) → 安排一次执行
```

当前提供两个实现。

`ManualExecutor` 只把任务放进队列，由测试代码调用 `RunOne` 或 `RunAll`。它不会在 Post 内部立刻恢复协程，因此便于验证确定的挂起和恢复顺序。

`ThreadPoolExecutor` 把恢复动作投递到项目已有的 `ThreadPool`。原版 ThreadPool 面向实时任务，队列满时会丢弃新任务；协程恢复不能静默丢失，因此适配器在线程池拒绝入队时会在当前线程执行恢复动作作为降级。

如果业务要求协程必须固定在某个线程恢复，应提供不会丢任务且具有明确线程归属的 Executor，不能依赖队列满时的降级路径。

Executor 的生命周期必须长于使用它的 TaskRunner。TaskRunner 不拥有 Executor。

## 数据等待怎样接入现有 Data 层

[data_wait.h](../data/data_wait.h) 提供 `WaitForData`，把 `DataVisitor` 和 `DataNotifier` 接到协程挂起机制上。

业务协程可以这样写：

```cpp
Task<void> Process(std::shared_ptr<DataVisitor<Message>> visitor) {
  while (true) {
    auto message = co_await WaitForData(*visitor);
    if (message) {
      Handle(**message);
    }
  }
}
```

完整流程是：

```text
协程进入 WaitForData
→ 先 TryFetch，已有数据就立即继续
→ 没有数据：注册通知回调并挂起
→ DataDispatcher 写入 CacheBuffer
→ DataNotifier 发出通知
→ 回调通过 weak_ptr 找到 TaskRunner
→ TaskRunner 把恢复动作 Post 给 Executor
→ Executor 恢复协程
→ await_resume 再次 TryFetch
→ 拿到消息并继续业务逻辑
```

通知线程不直接读取消息，也不直接运行用户回调。它只请求恢复协程。

## 怎样避免丢失唤醒

如果执行顺序是：

```text
协程检查缓存：暂时没有数据
Producer 写入并发出通知
协程开始注册通知回调
```

这次通知就发生在注册之前，协程可能一直睡眠。

`Notifier` 为每个订阅者保存一个原子递增的通知代次。协程在注册回调前后各读取一次代次：

- 两次相同：注册期间没有漏掉通知，正常挂起。
- 后一次更大：注册期间已经有数据到达，不再挂起，直接再次 TryFetch。

注册回调和检查代次之间还会使用等待状态锁，确保“通知回调恢复”和“协程决定不挂起”只有一个执行者，避免同一个协程被重复恢复。

## 多 Channel 数据等待

`WaitForData` 同时支持 1、2、3、4 个 Channel 的 `DataVisitor`。

多 Channel 访问者仍然使用 `AllLatest`：

- 主 Channel 更新时生成组合。
- `WaitForData` 返回一个 tuple，包含各 Channel 的 `shared_ptr`。
- 次 Channel 更新不会单独唤醒业务协程。

协程层没有改变 Data 层原有的融合策略，只是在融合结果缓存上增加了异步等待能力。

## 定时等待怎样实现

[sleep.h](../coroutine/sleep.h) 提供 `SleepFor`。

它不会调用线程池 worker 的 `sleep_for`，也不会为每次 Sleep 创建一条线程。`TimerService` 使用一条后台定时线程和一个最小堆：

```text
SleepFor(10ms)
→ 把到期时间和 weak TaskRunner 放进最小堆
→ 当前协程立即挂起
→ 定时线程等待最近到期项
→ 到期后请求 TaskRunner 恢复
→ Executor 决定在哪条 worker 上继续执行
```

如果 TaskRunner 已经被调用者释放，定时回调拿不到强引用，恢复不会发生，也不会访问已销毁对象。

## 取消和生命周期

当前同时支持协作停止和强制取消。

[task_context.h](../coroutine/task_context.h) 使用 C++20 `std::stop_source` 和
`stop_token` 表示停止状态。`WaitForData` 与 `SleepFor` 可以接收
`TaskContext`：

- 请求停止时，取消回调会唤醒正在等待数据或定时器的协程。
- 协程恢复后检查停止状态并主动 `co_return`。
- 数据、定时器和停止信号竞争同一个一次性恢复资格，谁先到达谁安排恢复。

这属于协作停止，业务代码仍会处理完当前正在执行的回调。

强制取消由 `TaskRunner::Cancel()` 完成：

```text
任务没有运行
→ 标记 done，销毁协程帧

任务正在另一个线程 Resume
→ 先记录 cancelled
→ 等本次 Resume 返回
→ 再销毁协程帧
```

无论哪种情况，协程帧都不会和正在执行的 `resume()` 并发销毁。释放最后一个
`shared_ptr<TaskRunner>` 仍然可以作为最后的取消兜底：

```text
最后一个 shared_ptr<TaskRunner> 释放
→ TaskRunner 销毁 Task
→ 协程帧销毁
→ 后续通知或定时回调的 weak_ptr 失效
```

当前还没有 `when_all`、`when_any`、结构化并发和任务组。长生命周期任务的
集中创建、停止和自动清理由
[scheduler_lifecycle.md](scheduler_lifecycle.md) 中的 Scheduler 完成。

恢复协程和销毁协程不能并发发生：

- 通知和定时回调先锁定 TaskRunner 的 weak_ptr。
- 锁定成功后，Executor 的任务闭包继续持有 TaskRunner。
- 只要有一次恢复正在排队或执行，TaskRunner 就不会被释放。

## SyncWait 的适用范围

`SyncWait` 只负责在当前线程驱动不需要外部事件的 Task，适合单测和启动阶段的小任务。

如果 Task 挂起在 `WaitForData` 或 `SleepFor`，它需要 Executor 和外部唤醒源。`SyncWait` 不会启动隐藏线程，也不会阻塞等待这些事件，而是报告错误。这类任务必须通过 `RunTask` 启动。

## 与原版 CRoutine 的对照

| 能力 | 原版 CRoutine | 当前实现 |
| --- | --- | --- |
| 挂起方式 | 普通函数中调用 `Yield()` | 显式 `co_await` |
| 调用栈 | 每个任务独立用户栈 | 不保留普通调用栈 |
| 状态保存 | 栈和寄存器 | 编译器生成的协程帧 |
| 恢复 | 上下文切换 | `coroutine_handle::resume()` |
| 数据等待 | `DATA_WAIT` 状态 | `WaitForData` awaiter |
| 唤醒 | 调度器更新任务状态 | DataNotifier → TaskRunner → Executor |
| 定时等待 | CRoutine::Sleep | TimerService + ResumeHandle |

这样做减少了用户栈和上下文切换，但接口发生了变化。组件代码需要根据“从哪里挂起”选择显式 `co_await`，不能继续使用可以在任意普通函数里调用的 `Yield()`。

## 测试覆盖

新增测试位于：

- `tests/coroutine_test.cpp`
- `tests/data_wait_test.cpp`
- `tests/task_context_test.cpp`

覆盖了：

- Task 懒启动、单次执行和移动语义
- 嵌套 `co_await` 的对称转移
- move-only 返回值
- 异常传播
- ManualExecutor 和 ThreadPoolExecutor
- 非阻塞 SleepFor
- 数据已经到达和稍后才到达两种路径
- 1 路和多路 DataVisitor 的异步等待
- 嵌套 Task 内部的异步等待和句柄传递
- TaskRunner 释放后的取消
- TaskContext 协作停止、注册清理和 Sleep 提前唤醒
- 没有 Executor 时 SyncWait 拒绝外部等待

## 面试问题

### 1. C++20 协程为什么叫无栈协程？

挂起时不会把当前普通函数调用栈完整保留下来。需要继续运行的局部状态放在编译器生成的协程帧里，恢复时执行 `coroutine_handle::resume()`。

### 2. 为什么还需要 TaskRunner 和 Executor？

C++20 只解决“怎么挂起和恢复”，不解决“由谁持有协程帧、在哪条线程恢复、如何避免并发恢复”。TaskRunner 管理生命周期和恢复串行化，Executor 决定运行线程。

### 3. 为什么 DataNotifier 不直接调用 resume？

通知线程属于数据分发路径，不应该承担组件处理和线程调度。回调只请求 TaskRunner 向 Executor 投递恢复动作，业务代码总在指定执行器中运行。

### 4. 怎样防止通知发生在注册之前？

通知器维护原子代次。协程在注册回调前后比较代次，如果注册期间通知已经发生，就不再挂起，而是直接再次读取缓存。

### 5. 为什么等待对象只保存 TaskRunner 的 weak_ptr？

等待事件可能永远不会发生。如果回调持有强引用，会让无人拥有的任务一直存活。弱引用允许调用者通过释放 runner 取消任务。

### 6. SleepFor 为什么不直接在线程池里 sleep？

阻塞线程会造成 worker 被长期占用，降低并发能力。当前实现把到期时间交给独立定时服务，协程本身挂起，到期后只投递恢复请求。

### 7. 当前方案和原版 CRoutine 的主要取舍是什么？

当前方案没有每个任务的独立用户栈，不需要保存完整寄存器和调用栈，更符合标准 C++20。代价是挂起点必须显式写成 `co_await`，原版可以在普通函数中直接调用 `Yield()` 的接口不能透明保留。
