# TaskManager 与调度策略

## 1. 这一层解决什么问题

CMW 的调度层有两个不同职责：

1. `Scheduler` 管理长期运行的协程任务，决定协程在哪个处理器上恢复。
2. `TaskManager` 接收普通的函数任务，把结果包装到 `future`，并让任务进入
   调度器的执行队列。

本项目保留了这两个职责，但没有移植原 CMW 的有栈 CRoutine。协程继续使用
`coroutine::Task` 和 `coroutine::Scheduler`；一次性函数任务由
`scheduler::WorkScheduler` 执行，`TaskManager` 提供 CMW 风格的提交入口。

这样拆分后，两个模型不会互相伪装：

- 需要 `co_await`、等待数据、协作取消的任务，交给项目的长期协程调度器。
- 只需要在指定线程池执行一次、通过 `future` 取结果的任务，交给
  `TaskManager` 和 `WorkScheduler`。

## 2. 配置结构

`config/scheduler_conf.h` 对应 CMW 的调度配置，主要字段如下：

| 字段 | 含义 |
| --- | --- |
| `policy` | `classic` 或 `choreography` |
| `default_proc_num` | 没有显式 Classic 配置组时，默认组的线程数 |
| `max_task_queue_size` | 每个执行组等待队列的容量；`0` 表示不设上限 |
| `process_level_cpuset` | 当前线程所在进程期望使用的 CPU 集合 |
| `classic_conf.groups` | Classic 模式下的处理器组 |
| `choreography_conf` | Choreography 的固定 processor、公共 pool 和任务映射 |

一个 Classic 任务配置包含任务名、优先级和所属组。组内还配置线程数量、
CPU 集合、线程调度策略和线程优先级。Choreography 任务配置包含任务名、
固定 processor 编号和优先级。

CPU 集合格式支持单点与范围，例如 `0,2,4-7`。线程调度策略支持
`SCHED_OTHER`、`SCHED_FIFO` 和 `SCHED_RR`。

CPU 亲和性和实时调度策略是“期望配置”，不是启动前提。普通容器进程通常
没有设置 `SCHED_FIFO` 的权限；设置失败时不终止线程，系统继续使用默认调度
策略。这种降级让同一份程序可以在开发机、容器和实时环境运行。

## 3. Classic 策略

Classic 的核心是“任务分组，组内按优先级调度”。

每个 `SchedGroup` 创建一个独立 `WorkerGroup`，线程数由 `processor_num`
决定，最小为 1。该组的线程只领取本组队列中的任务。

任务路由规则如下：

1. 配置在某个组内的任务名，固定路由到该组。
2. 没有显式配置的任务，路由到第一个组。
3. 完全没有 `groups` 时，创建一个名字为 `default_grp` 的组，线程数取
   `default_proc_num`，至少为 1。

因此，一个正在执行慢任务的 `control` 组不会占住 `planning` 组的线程。
不同业务组可以分别设置 CPU 和线程数量。

组内使用优先队列。优先级数值越大越先执行；优先级相同时按提交先后执行，
也就是 FIFO。相同优先级用递增序号排序，而不是依赖优先队列内部的不稳定
顺序。

## 4. Choreography 策略

Choreography 的目标是让指定任务固定到一个 processor，减少同一条业务链在
多个 CPU 之间迁移。

调度器会创建两类执行单元：

1. `choreography_processor_num` 个专用 processor，每个只有一个线程。
2. 一个包含 `pool_processor_num` 个线程的公共 pool。

任务配置中的 `processor` 在专用 processor 范围内时，任务只进入该
processor 的队列。未配置的任务进入 pool。配置的 processor 越界时，任务
退回到 pool，避免一个配置错误让任务没有线程可执行。

Choreography 没有把两个专用 processor 合并成一个普通线程池。每个专用
processor 始终只有一个 worker，所以同一任务反复提交时线程 ID 保持一致。
为不同 processor 配置不同 CPU 集合时，业务链就落在各自的 CPU 上。

## 5. 提交与结果语义

`WorkScheduler::Submit(task_name, function, args...)` 返回
`std::future<Result>`。它使用 `std::packaged_task` 保存以下语义：

- 函数返回值通过 `future.get()` 返回。
- 函数抛出的异常保存在 future 中，由 `future.get()` 重新抛出。
- move-only 参数和 move-only 返回值可以直接传递。
- 普通函数、lambda、函数对象和成员函数指针都由 `std::invoke` 调用。

任务被拒绝时返回无效 future，不抛同步异常。拒绝发生于调度器已经关闭，
或者在关闭过程中无法完成入队。调用者必须先检查 `future.valid()`。

`TaskManager` 提供三个入口：

```cpp
TaskManager manager(config);
auto first = manager.Enqueue([] { return 1; });
auto second = manager.EnqueueNamed("planning", [] { return 2; });

auto third = cyber::Async([] { return 3; });
```

前两个使用具体 `TaskManager` 对象。`cyber::Async` 使用进程级
`TaskManager::Instance()`，适用于不需要自定义调度配置的普通业务代码。

`TaskManager::Instance()` 第一次创建时会读取 `GlobalData` 中加载的
`scheduler_conf`。如果希望代码直接提供配置，可以使用
`TaskManager::InstanceWithConfig(config)`；进程级实例创建后不再运行中替换
配置，避免正在工作的线程失去所属队列。

## 6. 队列上限与背压

`max_task_queue_size` 限制“已经提交、尚未被 worker 取走”的任务数，不把
正在执行的 worker 算入队列。

`0` 表示不限制队列长度。非 0 且队列已满时，`Submit` 等待空位，直到：

- 某个 worker 取走任务并腾出空间；或者
- 调度器进入关闭状态。

这正是原 CMW 任务队列 `BlockWaitStrategy` 的核心含义。它不会丢掉已经
提交的任务，但会阻塞提交线程。业务代码不应在同一个组的 worker 内无限
等待该组队列，否则线程可能全部停在提交处。需要这种拓扑时，应给调用链
配置独立组或公共 pool。

## 7. 关闭过程

`Shutdown()` 的顺序是：

1. 原子地标记不再接收新任务。
2. 唤醒因队列容量而等待的提交线程。
3. 唤醒所有 worker。
4. worker 执行完已经进入队列的任务后退出。
5. join 所有工作线程。

关闭完成以后再次调用 `Shutdown()` 直接返回。关闭过程中新提交的任务得到
无效 future；关闭前已经成功入队的任务仍会执行并把结果写入 future。

`TaskManager::Shutdown()` 通过 exchange 保证调度器只关闭一次。
`TaskManager::CleanUp()` 只关闭进程级实例，不删除静态指针，避免其他线程
访问已经释放的对象。

## 8. 与原有调度模块的边界

| 模块 | 管理对象 | 典型用途 |
| --- | --- | --- |
| `coroutine::Scheduler` | 可挂起的 `Task` | 订阅回调、数据等待、定时等待 |
| `scheduler::WorkScheduler` | 一次执行的函数任务 | 一次计算、文件写入、后台通知 |
| `TaskManager` | `packaged_task` 和 future | 普通异步任务入口 |

`WorkScheduler` 不做协作取消，因为普通函数没有安全的挂起点。对一个正在
执行普通函数的线程强行停止会破坏其栈和资源状态。需要取消时有两种路径：

- 一次性任务通过业务自己的原子标志协作停止。
- 长期任务写成 C++20 协程，使用 `TaskContext`、`StopTask` 和 `CancelTask`。

## 9. 测试覆盖

`tests/work_scheduler_test.cpp` 验证：

- Classic 高优先级先执行。
- 相同优先级保持 FIFO。
- 不同组使用独立 worker，第一个组接收未知任务。
- Choreography 任务固定到同一个 processor。
- 公共 pool 用于未配置任务。
- 队列容量产生背压。
- 返回值、异常和 move-only 参数正确穿过 future。
- 关闭会排空已接收任务，并拒绝后续提交。

`tests/task_manager_test.cpp` 验证普通函数、成员函数、move-only 返回值、
异常传播、按名称路由、关闭行为，以及 `cyber::Async` 的进程级入口。
