# SysMo 进程与调度监控

## 1. CMW 原功能

CMW 的 `SysMo` 根据 `sysmo_start` 环境变量决定是否创建后台线程。线程每
100ms 调用一次 `Scheduler::CheckSchedStatus()`，打印 processor 正在执行的
任务或空闲状态。

它属于诊断功能，不参与消息发送、任务调度和生命周期管理。

## 2. 适配版能力

本项目保留相同的环境开关和只读定位，并补充两个项目实际需要的观测维度：

1. 进程指标：PID、RSS 和线程总数。
2. 调度指标：worker 数、忙碌数、排队任务数和每个执行组的状态。

```text
pid=1234 rss_bytes=... threads=8 timestamp_ns=...
scheduler_policy=classic workers=4 busy=1 queued=2
group[default_grp]=1/2 queued=2 cap=8192
group[control]=0/2 queued=0 cap=8192
```

状态文本来自一次快照。生成日志时不会修改任务、抢占 worker 或创建新的
`TaskManager`。

## 3. 调度快照

`WorkScheduler::Snapshot()` 返回：

```text
policy
worker_count
busy_workers
queued_tasks
groups[]
```

每个 `GroupStats` 包含：

- 组名称。
- worker 数量。
- 当前正在执行任务的 worker 数量。
- 正在等待的任务数量。
- 队列容量；0 表示不设上限。

worker 从队列取出任务时在组锁内增加 `busy_workers`，任务函数返回后减少。
任务结束写入 future 和 worker 更新忙碌计数不是同一个同步点，因此刚通过
`future.get()` 观察到一个任务完成时，极短时间内仍可能看到 busy 为 1。这只
是统计快照延迟，不影响任务执行结果。

`TaskManager::SchedulerSnapshot()` 只返回已经创建且未关闭的调度器。它用于
监控，不会调用 `TaskManager::Instance()` 强制创建调度器。

## 4. 启动方式

通过环境变量启用：

```bash
sysmo_start=1 ./program
```

也支持项目命名更明确的新变量：

```bash
CYBER_SYSMO_START=1 CYBER_SYSMO_INTERVAL_MS=100 ./program
```

间隔会限制在 10ms 到 60000ms，默认值为 100ms。

进程级单例：

```cpp
cyber::SysMo* sysmo = cyber::SysMo::Instance();
sysmo->CheckSchedulerStatus();
cyber::SysMo::CleanUp();
```

需要测试或工具内显式启动时：

```cpp
sysmo->ForceStart(50);
// 程序结束前
sysmo->Shutdown();
```

`ForceStart` 忽略环境变量。`Shutdown` 会唤醒条件变量、等待监控线程退出，
并允许重复调用。

## 5. 进程指标来源

RSS 从 `/proc/self/statm` 读取驻留页数，再乘以系统页大小。

线程数从 `/proc/self/status` 中的 `Threads:` 字段读取。读取失败时指标返回
0，不抛异常，也不影响调度器或其他监控字段生成。

Linux 的 `/proc` 接口属于操作系统提供的只读信息，不需要额外依赖。

## 6. 关闭与并发

`ForceStart` 和 `Shutdown` 使用生命周期互斥量保护：

- 多个线程同时 `ForceStart` 时只创建一个监控线程。
- `Shutdown` 先设置停止标记，再通知等待中的监控线程。
- 监控线程退出后由 `Shutdown` join。
- 关闭后再次 `ForceStart` 返回 false。

监控循环使用条件变量等待，不通过 `sleep_for` 固定睡眠。这样关闭操作可以
立即唤醒线程，不需要等到整个监控周期结束。

## 7. 测试覆盖

`tests/sysmo_test.cpp` 验证：

- 调度器策略、worker、忙碌数、队列任务数和组信息进入状态文本。
- 不存在的调度器不会被监控行为顺带创建。
- RSS 和线程数可以从 `/proc` 读取。
- 监控线程可以显式启动、关闭和重复关闭。
- 关闭后不能重新启动已关闭的监控对象。
