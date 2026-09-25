# CMW 功能补齐清单

本清单记录 `/home/ypj/cmw_source/cmw` 与本项目的逐模块对应关系。目标是补齐
可用功能，同时保留本项目已经完成的改造：C++20 无栈协程、Protobuf/RawMessage
序列化、现代资源生命周期和更严格的边界检查。

## 1. 总体状态

| CMW 模块 | 本项目实现 | 状态 |
| --- | --- | --- |
| `base` | `base/` | 已齐：队列、对象池、锁、信号、线程池、宏和等待策略 |
| `blocker` | `blocker/` | 已齐：最近消息、历史深度、Observe 和多订阅管理 |
| `class_loader` | `class_loader/` | 已齐：动态库、类注册、按基类创建、多库管理和安全卸载 |
| `common` | `common/` | 已齐：GlobalData、环境变量、路径、配置、Hash、ToInt |
| `component` | `component/` | 已补齐：0 到 4 路消息组件、TimerComponent、生命周期 |
| `conf` | `conf/` | 已提供默认可解析配置，并支持 CMW 原配置结构 |
| `config` | `config/` | 已齐：Scheduler、Classic、Choreography、QoS、角色、传输 |
| `croutine` | `coroutine/`、`scheduler/` | 已替代：C++20 无栈协程与 TaskRunner |
| `data` | `data/` | 已齐：Cache/ChannelBuffer、Dispatcher、Notifier、Visitor、融合 |
| `discovery` | `discovery/` | 已适配：Node/Channel 管理、拓扑查询、跨进程 RTPS 广播 |
| `event` | `event/` | 已齐：传输/调度事件、异步缓存、容量和关闭排空 |
| `init` | `init.{h,cpp}`、`state.h` | 已齐：初始化、状态和统一清理 |
| `log` | `log/` | 已齐：日志、文件轮转、流式输出 |
| `node` | `node/` | 已齐：Node、Publisher、Subscriber、Blocker 与拓扑关系 |
| `scheduler`、`task` | `scheduler/`、`task/` | 已补齐：Classic、Choreography、TaskManager、Future |
| `serialize` | `message/`、`proto/` | 已替代：Protobuf、RawMessage、message_traits |
| `sysmo` | `sysmo/` | 已补齐：周期监控、进程指标、调度快照 |
| `time` | `time/` | 已齐：Time、Duration、Rate |
| `transport` | `transport/` | 已补齐：进程内、SHM、RTPS、HYBRID、分发和拓扑通知 |

## 2. 核心架构对应

### 2.1 协程与调度

CMW 使用有栈 CRoutine 和汇编上下文切换。本项目使用：

- `coroutine::Task<T>`：lazy C++20 无栈协程。
- `TaskRunner`：协程帧生命周期、串行恢复和取消。
- `Scheduler`：长期协程任务管理。
- `ThreadPoolExecutor`：把恢复动作投递到 ThreadPool。
- `WorkScheduler`：普通一次性函数任务的 Classic/Choreography 路由。
- `TaskManager`：`packaged_task + future` 兼容入口。

两者职责分开：可挂起任务使用协程调度器，普通异步函数使用 TaskManager。

### 2.2 序列化

CMW 使用自定义 `DataStream` 和 `Serializable`。本项目按照之前确定的方向，
使用原版 CyberRT 的 Protobuf 方案：

- Protobuf 生成类通过 `message_traits` 编解码。
- `RawMessage` 承载已经编码的不透明字节。
- `MessageHeader` 保存类型信息。
- SHM 和 RTPS 都传递同一套 HC 字节，不区分业务 Message 的具体类型。

### 2.3 发布订阅

共同的数据路径是：

```text
Publisher
→ Transmitter
→ 进程内总线 / SHM 环形队列 / RTPS
→ Receiver
→ DataDispatcher
→ CacheBuffer + DataNotifier
→ DataVisitor
→ DataProcessor 协程
→ Subscriber Blocker + callback
```

`Subscriber` 的回调执行在 `CoroutineRuntime` worker 上，不在 RTPS/SHM 接收
线程上。

### 2.4 服务发现

CMW 使用 NodeManager、ChannelManager 和 TopologyManager 维护拓扑，再通过
RTPS 广播 ChangeMsg。本项目保留这三个管理器和 ChangeBus：

- 本地 Join/Leave 更新对应 Manager。
- 变更先通知本地监听者，再交给 TopologyBridge。
- TopologyBridge 用 Protobuf + RTPS 发往其他进程。
- 远端变化通过 ApplyRemote 更新本地表，不再次广播。
- 通知按 process_id 避免接收自己发出的副本。

CMW 内部的 Graph/Warehouse 辅助容器改成了带锁的直接表结构，查询结果保持
Writer/Reader/Node 关系的语义。

## 3. 关键适配差异

这些差异是有意的实现改进，不改变上层使用方式。

### 3.1 SHM

CMW 同时提供 XSI Segment 和 POSIX Segment，并用全局 Indicator 或 UDP 多播
通知。本项目统一使用 POSIX Segment：

- 每个 Channel + MessageType 一个共享段。
- 8 个循环槽，每槽最大 1 MiB。
- `flock` 保护跨进程读写，进程退出时内核自动释放锁。
- 每个共享段对应一个命名信号量，写入后直接唤醒该 Channel 的接收者。
- 每个 Receiver 自己保存 sequence，慢读取时跳到最旧保留消息。

不在一个项目里同时维护 SysV SHM、POSIX SHM 和 UDP 广播三套存储路径，可以
减少平台差异和资源清理问题。CMW 的动态 Block 扩容改成固定安全上限，避免
跨进程共享段重建和重映射窗口。

### 3.2 HYBRID

CMW 的 HYBRID 枚举没有完整实现。本项目把一条消息同时发送到进程内、SHM 和
RTPS：

- 同进程走零序列化的进程内路径。
- 同主机跨进程可走 SHM。
- 跨主机可走 RTPS。
- HybridReceiver 按 `(sender_id, seq_num)` 对最近 256 条消息去重。

该方案不需要缓存接收者位置关系；关系变化时也无需重建 Transmitter。代价是
发送侧有多后端开销，因此对时延敏感的 Channel 应显式选择单一模式。

### 3.3 Component

CMW 仓库中的 Component 主要是占位文件。本项目参考原版 CyberRT 补成可运行
实现：

- `Component<M0...M3>` 使用 DataVisitor 做多路最新值融合。
- Proc 在 CoroutineRuntime 上执行。
- `TimerComponent` 用条件变量等待固定周期。
- `GetProtoConfig` 同时支持二进制 Protobuf 和 TextFormat。

### 3.4 ClassLoader

CMW 使用裸指针、全局 map 和手工计数。本项目改成：

- 共享库状态的引用计数所有权。
- 返回对象通过 deleter 持有 LoadedLibrary。
- 先解除注册再 `dlclose`。
- 主程序和插件共享同一个注册表实例。
- 加载失败通过异常或 false 明确返回。

这保证“先卸载库、后销毁对象”不会调用已经解除映射的代码。

### 3.5 PerfEvent 与 SysMo

CMW 的 PerfEventCache 默认关闭，也没有真正读取配置。本项目增加：

- 配置化文件、队列容量和 flush 阈值。
- 环境变量和首次创建前 `Configure`。
- 队列满时非阻塞丢弃和计数。
- 关闭时排空已接收事件。
- SysMo 周期快照包含进程 RSS、线程数及每个调度组的忙碌/排队状态。

## 4. 兼容头文件

保留 CMW 历史路径，旧代码可以直接包含：

- `base/atmoic_hash_map.h`
- `config/RoleAttributes.h`
- `config/classic_conf.h`
- `config/choreography_conf.h`
- `data/all_latest.h`
- `data/data_fusion.h`
- `discovery/specific_manager/manager.h`
- `component/timer_compoent.h`

实现本身位于本项目统一后的文件，转发头只负责兼容旧 include 路径。

## 5. 验证范围

普通 Debug 构建运行全部 CTest：

- 所有启用测试通过。
- 原有 `AtomicHashMap` 并发 Get/Set 已知风险用例保持 Disabled。

ASan/UBSan 已覆盖：

- Scheduler、TaskManager、WorkScheduler
- SHM 环形队列与跨进程通信
- RTPS、拓扑跨进程广播
- ClassLoader 真实动态库加载
- PerfEvent 异步文件写入
- Component、TimerComponent、SysMo
- HYBRID 多后端去重

跨进程测试均通过 `fork()` 创建真实子进程，不是只做同进程模拟。
