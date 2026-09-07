# 协程 Scheduler 与任务生命周期

`TaskRunner` 解决了单个根协程“由谁持有、由谁恢复”的问题，但真实组件不适合手动保存大量 runner。下一步需要一层任务管理器，把创建、查找、停止、取消和自动清理集中起来。

项目中的实现位于：

- `scheduler/scheduler.h`
- `scheduler/data_processor.h`
- `coroutine/task_context.h`

这一层不创建新线程。Executor 仍然决定协程在哪条线程运行，Scheduler 只管理任务状态和生命周期。

## 它替代了原版 Scheduler 的哪部分

原版 CyberRT 的 `Scheduler::CreateTask()` 主要完成：

```text
注册任务名称
→ 创建 CRoutine
→ 放入 Processor 的任务上下文
→ 给 DataVisitor 注册通知回调
→ 通知时唤醒任务
```

当前无栈协程版本拆成两部分：

```text
Scheduler
→ 创建 TaskContext 和 TaskRunner
→ 放入任务表并启动

WaitForData
→ 数据通知时恢复实际挂起的 coroutine_handle
```

当前不需要让 Scheduler 再保存 `DATA_WAIT` 状态，也不需要 `NotifyProcessor(task_id)` 去猜哪个任务应该恢复。等待对象已经知道自己的协程句柄和 TaskRunner。

## 整体结构

```text
Scheduler
└── 活动任务表
    ├── task_id 1 → TaskContext 1 + TaskRunner 1
    ├── task_id 2 → TaskContext 2 + TaskRunner 2
    └── task_id 3 → TaskContext 3 + TaskRunner 3

TaskRunner
└── 根 Task / 协程帧

TaskContext
└── stop_token + 可取消等待注册
```

`Scheduler::CreateTask()` 返回 `TaskHandle`。活动任务表也会持有 runner，因此调用者暂时不保存 handle 时，任务仍然可以继续运行。

任务结束后，完成回调会把条目从活动任务表移除。TaskHandle 仍持有 TaskRunner，所以调用者之后还可以检查：

- `Done`
- `Cancelled`
- `Exception`
- 任务是否收到过停止信号

这样活动任务表不会保留已经结束的任务，同时异常和最终状态也不会丢失。

## 为什么先注册任务，再启动协程

创建过程分成两步：

```text
创建 TaskContext
→ 工厂返回 lazy Task
→ 创建未启动的 TaskRunner
→ 写入活动任务表
→ 调用 runner.Start()
→ 首次投递 Executor
```

不能先启动再插入任务表。Executor 可能非常快，任务可能在注册完成之前就运行结束。完成回调删除条目时会找不到它，随后任务表又把它插入，最终留下已经结束却无法清理的活动任务。

`TaskRunner::Create()` 只创建，`Start()` 才投递首次恢复，消除了这个竞态。

## DataProcessor 怎样使用

[data_processor.h](../scheduler/data_processor.h) 把 `DataVisitor` 包装成长期运行的协程：

```cpp
auto handle = scheduler.CreateTask(
    "lidar_processor",
    [visitor](std::shared_ptr<coroutine::TaskContext> context) {
      return RunDataProcessor(
          visitor, std::move(context),
          [](const std::shared_ptr<Lidar>& message) {
            Process(*message);
          });
    });
```

协程内部只做四件事：

```text
检查 stop_token
→ co_await WaitForData
→ 得到消息后调用用户回调
→ 回到循环继续等待
```

它支持单 Channel 和 2、3、4 路 `DataVisitor`。多路访问仍沿用 `AllLatest` 的主 Channel 触发策略。

DataProcessor 不依赖 Node、Reader、Writer 或 Transport。它只依赖数据访问、任务上下文和协程等待。

## 协作停止：StopTask

`StopTask(id)` 只调用对应 `TaskContext::RequestStop()`，不会直接销毁协程。

正在 `WaitForData` 或 `SleepFor` 上等待的任务会被立即唤醒：

```text
StopTask
→ stop_token 变为 stop_requested
→ 取消注册回调请求 TaskRunner 恢复
→ Executor 恢复协程
→ WaitForData 返回空结果
→ DataProcessor 检查 stop_token
→ co_return
→ 正常结束并自动移出任务表
```

这属于协作停止：

- 正在执行的用户回调不会被打断。
- 业务代码有机会执行局部对象析构和收尾逻辑。
- TaskRunner 的 `Cancelled` 为 false，任务属于正常完成。

如果用户回调本身执行很久，StopTask 必须等当前回调返回后才有机会退出。这是协作式取消的正常语义。

## 强制取消：CancelTask

`CancelTask(id)` 同时完成两件事：

1. 请求 TaskContext 停止。
2. 调用 TaskRunner::Cancel 标记强制取消。

任务如果没有运行，会立即销毁协程帧。

任务如果正在另一个线程执行，不会从外部直接销毁它。Cancel 只记录 cancelled；等当前一次 `resume()` 返回后，TaskRunner 再销毁协程帧并标记 Done。

因此强制取消也有明确边界：

```text
CancelTask 返回
不等于任务一定已经停止运行

TaskHandle::WaitFor 返回或 Done == true
表示协程已经不会继续访问业务对象
```

组件准备释放业务对象时，应等待任务真正离开运行状态。

## StopAll 和 CancelAll

`StopAll()` 对活动任务表中的全部任务请求协作停止，返回收到请求的任务数量，通常用于组件正常关闭。

`CancelAll()` 会清空活动任务表，并强制取消全部 TaskRunner。Scheduler 析构时调用它，避免 Scheduler 销毁后仍留下受管理的任务。

即使 Scheduler 已经析构，TaskHandle 仍可保留 runner 并检查最终状态。Executor 必须继续存在，直到已经投递的恢复闭包处理完毕。

## 任务表为什么自动清理

TaskRunner 支持一个完成回调。Scheduler 注册的完成回调只做一件事：从活动任务表删除对应 ID。

完成回调捕获内部状态的 `weak_ptr`，不是 Scheduler 裸指针：

- 任务完成时 Scheduler 仍然存在，就正常删除条目。
- Scheduler 已经销毁，弱引用失效，不会访问悬空对象。
- 任务表持有 runner，runner 的完成回调只弱持有任务表，不形成引用循环。

## 为什么 TaskHandle 和任务表都持有 runner

如果只有 TaskHandle 持有 runner，调用者丢掉 handle 就会意外取消后台任务。

如果只有任务表持有 runner，任务完成后即使调用者仍拿着 ID，也无法再获取协程异常或取消状态。

两边各持有一份 shared_ptr：

```text
运行期间：活动任务表 + TaskHandle 都能访问 runner
完成后：活动任务表删除，TaskHandle 仍能观察最终状态
两者都释放：TaskRunner 和协程帧彻底销毁
```

## TaskContext 怎样唤醒等待点

TaskContext 对外提供 C++20 `stop_token`，内部维护可取消等待注册表。

每次 `WaitForData` 或 `SleepFor` 会创建一个 `CancellationRegistration`：

- awaitable 强持有 registration。
- TaskContext 只保存弱引用。
- 数据或定时器先完成时，awaitable 析构，registration 从上下文清理。
- RequestStop 先锁住仍然有效的 registration，再在锁外执行回调。

取消回调、DataNotifier 和 TimerService 竞争同一个等待状态锁。只有第一个到达者能请求 TaskRunner 恢复，避免数据到达和停止同时出现时恢复两次。

## 为什么恢复的是实际挂起句柄

早期设计只让 TaskRunner 恢复根 Task 的 `coroutine_handle`。当根 Task `co_await` 子 Task 后，真正挂起的是子协程；通知到来时恢复根句柄会跳过子协程的 `await_resume`。

当前恢复接口携带实际 `coroutine_handle`：

```text
子协程挂起
→ 等待对象保存子协程句柄
→ 通知到来时恢复子协程
→ 子协程 co_return
→ final_suspend 对称转移回父协程
```

普通 Task、嵌套 Task、DataWait 和 Sleep 都使用这一规则。

## 与原版 Scheduler 的边界

当前实现保留最核心的任务生命周期能力：

- 按任务名创建
- 分配任务 ID
- 等待、停止、取消
- 任务失败后保留异常
- 完成后从活动表清理

当前暂不提供：

- CPU 亲和性
- 实时线程优先级
- Classic / Choreography 调度策略
- 多核 work stealing
- 全局配置解析和节点名称映射
- Service Discovery 拓扑

这些属于多核性能调优和系统级配置。当前 Executor 已经决定运行线程，先实现确定的任务生命周期，再增加实时调度策略，不会改变上层 DataProcessor 接口。

## 测试覆盖

新增测试：

- `tests/task_context_test.cpp`
- `tests/scheduler_test.cpp`

覆盖：

- TaskContext 只触发一次取消
- 取消注册对象析构后自动失效
- Stop 提前唤醒长时间 Sleep
- 任务完成后自动移出活动任务表
- DataProcessor 处理单路和多路数据
- StopTask 协作退出
- StopAll 同时唤醒多个处理器
- CancelTask 强制取消挂起任务
- 强制取消正在运行的任务时，等 Resume 返回后才标记 Done
- Scheduler 析构时取消剩余任务
- 任务自动清理后 TaskHandle 仍保留异常

## 面试问题

### 1. Scheduler 和 Executor 有什么区别？

Executor 决定任务在哪条线程执行；Scheduler 决定有哪些任务、任务 ID、停止上下文和生命周期。Scheduler 把恢复请求交给 Executor，不直接管理 worker 线程。

### 2. StopTask 和 CancelTask 有什么区别？

StopTask 是协作停止，通过 stop_token 唤醒等待点，任务正常退出。CancelTask 是强制取消，除发送停止信号外还会让 TaskRunner 在安全时机销毁协程帧。

### 3. 为什么任务已经 Cancel，Done 还可能暂时是 false？

强制取消不能从另一个线程直接销毁正在执行的协程帧，必须等当前 `resume()` 返回。这个期间 Cancelled 为 true，但 Done 保持 false。

### 4. 为什么完成回调使用 weak_ptr 保存任务表？

任务完成时间可能晚于 Scheduler 生命周期。完成回调只负责清理活动表，不能强持有 Scheduler；弱引用能避免悬空访问和所有权循环。

### 5. 为什么先插入任务表，再 Start 协程？

Executor 可能在 Start 后立刻完成协程。如果任务表还没有条目，完成回调无法删除它，随后再插入就会留下已经结束的活动任务。先注册再启动消除了这个竞态。

### 6. 为什么 TaskContext 同时提供 stop_token 和内部注册表？

stop_token 表示“是否停止”，不会主动恢复挂在 DataWait 或 SleepFor 上的协程。内部注册表保存等待者的弱引用，RequestStop 时主动请求恢复实际协程句柄。

### 7. 为什么等待对象不长期强持有 TaskContext？

取消注册只需要在等待期间有效。注册对象析构后，上下文只保存一个已经失效的弱引用，不会因为曾经等待过而延长协程或数据的生命周期。
