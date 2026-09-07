# 整体架构

CMW 分为应用接口、通信、拓扑发现、数据缓存、协程调度和基础库。

上层使用 Channel 表达发布订阅关系。下层找出对端、传输数据并触发回调。

## 分层结构

```text
┌─────────────────────────────────────────────────────┐
│ 应用接口                                             │
│ Node、Publisher、Subscriber                         │
└─────────────────────────────────────────────────────┘
                          ↓
┌──────────────────────┬──────────────────────────────┐
│ 拓扑发现             │ 通信                          │
│ TopologyManager      │ Transport                     │
│ NodeManager          │ Transmitter / Receiver        │
│ ChannelManager       │ Dispatcher                    │
│ Graph                │ RTPS / SHM                    │
└──────────────────────┴──────────────────────────────┘
                          ↓
┌─────────────────────────────────────────────────────┐
│ 数据缓存与执行                                       │
│ DataDispatcher → ChannelBuffer → DataVisitor        │
│                         ↓                            │
│                   CRoutine / Scheduler               │
└─────────────────────────────────────────────────────┘
                          ↓
┌─────────────────────────────────────────────────────┐
│ 基础支撑                                             │
│ base、common、config、time、log、serialize           │
└─────────────────────────────────────────────────────┘
```

拓扑发现提供发布者和订阅者的关系。通信模块使用这些关系启用接收端或发送端。数据缓存接收通信模块写入的消息，再通知调度器执行对应协程。

## 应用接口

`Node` 是通信行为的组织单位。一个 Node 可以创建多个 Publisher。它也可以创建多个 Subscriber。

创建 Node 时，`NodeChannelImpl` 会向 NodeManager 注册节点。

`Publisher<MessageT>` 面向发送方。它持有 `Transmitter`，把消息交给传输层，并向 ChannelManager 注册为 Writer。

`Subscriber<MessageT>` 面向接收方。它创建 DataVisitor 和协程任务。

Subscriber 通过 ReceiverManager 获取当前 Channel 的 Receiver。随后，它向 ChannelManager 注册为 Reader。

Publisher 和 Subscriber 使用模板绑定消息类型。业务代码只处理消息对象。它不直接依赖 RTPS 或共享内存。

## 序列化

`serialize` 模块把 C++ 对象转换为字节流，再恢复成对象。主要类型有 `DataStream`、`Serializable` 和 `SERIALIZE`。

序列化结果会进入 RTPS 消息载荷，也会写入共享内存 Buffer。接收端完成反序列化后，才把消息对象交给上层。

## 通信模块

`transport` 负责发送、接收和按 Channel 分发消息。主要类型如下：

| 类型 | 职责 |
| --- | --- |
| Transport | 创建发送端和接收端，管理 Participant |
| Transmitter | 发送端接口 |
| Receiver | 接收端接口 |
| Dispatcher | 按 Channel 查找回调和读取器 |
| RtpsTransmitter、RtpsReceiver | 使用 Fast DDS RTPS 收发数据 |
| ShmTransmitter、ShmReceiver | 使用共享内存收发数据 |
| Endpoint | 保存通信实体的身份和属性 |
| MessageInfo | 保存发送者、序号等附加信息 |

发送端和接收端通过继承实现接口替换。当前实现有两类后端：RTPS 和 SHM。

Transport 是单例。它创建一个 Fast DDS Participant，再把 Participant 传给 RTPS 发送端。

RtpsDispatcher 和 ShmDispatcher 也是单例。它们复用同一 Channel 的底层资源。

## 拓扑发现

`discovery` 负责维护系统中的 Node、Writer 和 Reader。TopologyManager 持有 NodeManager 和 ChannelManager。

NodeManager 管理节点信息。ChannelManager 管理 Channel 上的 Writer 和 Reader。它还维护节点之间的关系。

节点和角色加入、退出时，模块广播 `ChangeMsg`。这些消息通过 Fast DDS RTPS 发出，其他进程收到后更新自己的拓扑。

ChannelManager 使用有向图保存节点关系。顶点是 Node。边是 Channel。

边从 Writer 所在 Node 指向 Reader 所在 Node。仓库组件按节点 ID 或 Channel ID 查询角色。

Publisher 和 Subscriber 会监听拓扑变化。新的订阅方出现时，发布端启用对应通信资源。新的发布方出现时，订阅端启用对应接收资源。

## 数据缓存

通信线程收到数据后，把消息交给 `DataDispatcher`。DataDispatcher 根据 `channel_id` 找到关联的 `CacheBuffer`，写入消息，再调用 `DataNotifier`。

`ChannelBuffer` 保存一个 Channel 的缓存。`CacheBuffer` 使用环形数组保存消息，并通过锁保护读写。

`DataVisitor` 为协程提供取数接口。它持有 ChannelBuffer，并注册通知回调。通知到来后，调度器可以恢复等待该 Channel 数据的协程。

## 协程与调度

`CRoutine` 表示一个用户态协程。每个协程有独立栈，通过汇编代码保存寄存器，并切换栈指针。

`SchedulerClassic` 创建多个 Processor 线程。Processor 从所属组中查找优先队列。

Processor 选取 READY 状态的协程，再调用 `Resume()` 执行。

Subscriber 的协程会循环调用 `DataVisitor::TryFetch()`。没有数据时，协程进入 DATA_WAIT 并让出线程。收到数据通知后，调度器重新运行协程。

调度器还负责设置 CPU 亲和性和线程调度策略。配置可以指定线程组、优先级、CPU 集合和调度方式。

## 基础库

基础库为上层提供常用组件：

| 目录 | 内容 |
| --- | --- |
| base | 队列、哈希表、读写锁、信号槽、线程池和对象池 |
| common | 环境、文件、进程信息和宏 |
| config | 角色属性、QoS、调度和通信配置 |
| time | 时间、时间间隔和速率控制 |
| log | 日志接口和文件输出 |

这些模块提供通用能力。学习时要把它们和通信过程对应起来，避免只背单个类的名称。

## 源码目录索引

| 目录 | 主要职责 |
| --- | --- |
| node | 创建和管理 Publisher 和 Subscriber |
| transport | 发送、接收和分发，以及 RTPS 和 SHM 后端 |
| discovery | 节点和 Channel 的发现与拓扑关系 |
| data | 消息缓存、通知和 DataVisitor |
| croutine | 协程上下文和状态 |
| scheduler | 协程队列、线程和调度策略 |
| serialize | 二进制序列化和反序列化 |
| base | 并发和通用数据结构 |
