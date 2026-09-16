# CMW Node、Publisher 与 Subscriber

Node 是应用创建发布端和订阅端的入口。Publisher 和 Subscriber 负责通信语义，
具体的消息发送与接收交给 Transport。

实现位于：

- `node/node.h`
- `node/node_channel_impl.h`
- `node/publisher.h`
- `node/subscriber.h`
- `init.h`

## Node 做什么

Node 本身不直接发送或接收消息。它负责：

```text
Node
├── 保存 Node 名称和命名空间
├── 填写 Host、进程和 Node 元数据
├── 创建 Publisher<MessageT>
├── 创建 Subscriber<MessageT>
├── 按 Channel 查找订阅者
└── 批量 Observe / ClearData
```

创建 Node 时会填写：

- Host 名称和 IP
- 当前进程 ID
- Node 名称
- Node ID

这些信息会被后续创建的 Publisher 和 Subscriber 继承。

## NodeChannelImpl

`NodeChannelImpl` 是 Node 内部真正创建通信端点的地方。

创建 Publisher 或 Subscriber 时会补全 RoleAttributes：

```text
Host / 进程信息
Node 名称和 ID
Channel 名称和 Channel ID
消息类型名
端点唯一 ID
```

Channel ID 来自 `GlobalData::RegisterChannel()`，所以不同 Node 只要使用同一个
Channel 名称，就会得到同一个 Channel ID，Transport 可以据此找到彼此。

同一个 Node 中，相同 Channel 只允许创建一个 Subscriber。CMW 这样做是为了避免
一个 Node 内部出现两个含义相同的订阅对象，把消息重复保存到同一份业务通道。

不同 Node 可以分别创建同一个 Channel 的 Subscriber。

## Publisher

Publisher 管理发送端的生命周期：

```text
构造 Publisher
→ Init
→ Transport::CreateTransmitter<MessageT>
→ Enable
→ Publish
→ Shutdown / Disable
```

`Publish` 支持两种调用：

- 传入业务消息，内部创建 `shared_ptr`。
- 直接传入 `shared_ptr`，避免复制大对象。

与 CMW 对齐，Node 创建的 Publisher/Subscriber 默认使用 Fast DDS RTPS。
Transmitter 会把消息交给同一 Channel、同一消息类型的全部匹配 Receiver，并附带
发送者 ID 和递增序号。

RTPS 和共享内存后端需要把消息转换为字节，因此 `MessageT` 必须满足
`message_traits` 的序列化接口，例如 Protobuf 生成类或 `RawMessage`。
`OptionalMode::kIntraProcess` 直接传递 `shared_ptr`，可以发送普通 C++ 类型；
当前通用 Node 测试使用 `RawMessage`，覆盖默认 RTPS 路径。

Publisher 初始化失败、已经关闭或传输后端拒绝发送时，`Publish` 返回 false。

`HasSubscriber` 和 `GetSubscribers` 已经保留 CMW 接口，但要等拓扑模块接入
ChannelManager 后才能返回真实订阅关系。

## Subscriber

Subscriber 同时支持两种读取方式。

### 回调模式

创建 Subscriber 时传入回调：

```text
Publisher 发送
→ Receiver
→ Subscriber::Enqueue
→ Blocker 保存
→ 用户回调
```

### Observe 模式

不传回调，业务主动读取：

```text
Publisher 发送
→ Receiver
→ Subscriber::Enqueue
→ Blocker published 队列

业务调用 Observe
→ published 复制到 observed
→ GetLatestObserved / GetOldestObserved / Begin / End
```

同一个 Subscriber 可以同时保留两种能力：消息总是进入 Blocker，存在用户回调
时再额外调用回调。

## 消息历史和延迟

Blocker 保存的深度初始来自 QoS 的 `depth`。Subscriber 提供：

- `SetHistoryDepth`
- `GetHistoryDepth`
- `HasReceived`
- `Empty`
- `ClearData`
- `Observe`
- `GetLatestObserved`
- `GetOldestObserved`
- `GetDelaySec`

`HasReceived()` 判断 published 队列是否有消息，`Empty()` 判断 observed 队列
是否为空。两者含义不同：收到消息后还没有调用 Observe 时，会出现
“HasReceived 为 true，但 Empty 仍为 true”。

`GetDelaySec()` 默认返回 -1；收到第一条消息后开始计算距当前时间的延迟。

## 接收线程与业务回调隔离

Subscriber 在初始化时会创建：

```text
DataVisitor<MessageT>
TaskContext
DataProcessor 协程任务
```

RTPS/SHM Receiver 的回调只做：

```text
DataDispatcher<MessageT>::Dispatch
```

调度器 worker 恢复 DataProcessor 后，才执行 Blocker 保存和用户回调：

```text
Receiver 接收线程
→ DataDispatcher 写 ChannelBuffer
→ DataNotifier 请求恢复
→ CoroutineRuntime 线程池
→ DataProcessor::TryFetch
→ Blocker::Publish
→ Subscriber 用户回调
```

因此耗时业务回调不会阻塞 Fast DDS ReaderListener 线程或 SHM 轮询线程，和 CMW
使用 DataVisitor + Scheduler 的核心边界一致。

`scheduler/runtime.h` 提供进程级 `CoroutineRuntime`，内部包含 ThreadPool、
ThreadPoolExecutor 和 Scheduler。Subscriber Shutdown 会依次：

1. Disable Receiver，停止接收新消息。
2. 请求 DataProcessor 停止，通过 TaskContext 唤醒 WaitForData。
3. 等待协程退出，必要时强制取消。
4. 释放 DataVisitor/ChannelBuffer。
5. 离开拓扑。

## Init 和 Clear

`Init(binary_name)` 负责：

1. 初始化日志。
2. 创建 GlobalData。
3. 把状态切到 `STATE_INITIALIZED`。

重复调用 Init 不会重新初始化。

`Clear()` 把状态切到关闭，并通知 Transport 停止创建新端点。

`CreateNode()` 检查空 Node 名称并创建 Node，与 CMW 的使用方式一致。

## 发布订阅完整链路

当前实现已经能够完成：

```text
CreateNode
→ CreatePublisher<MessageT>
→ CreateSubscriber<MessageT>
→ Publisher::Publish
→ RtpsTransmitter + Fast DDS Participant
→ Fast DDS RTPSWriter
→ Fast DDS RTPSReader + RtpsDispatcher
→ DataDispatcher
→ DataVisitor + DataProcessor 协程
→ Blocker 历史 + Subscriber 用户回调
```

显式选择 `kIntraProcess` 时，链路可替换为进程内 Bus；选择 `kShm` 时通过 POSIX
共享内存传输。上层 Node/Publisher/Subscriber 接口不变。

## 测试覆盖

`tests/node_test.cpp` 覆盖：

- 创建 Node 和拒绝空名称
- 创建 Publisher/Subscriber 并补全 Channel ID
- 同 Node 重复 Subscriber 拒绝
- Publisher 到 Subscriber 的端到端消息
- 回调模式和历史深度
- 没有回调时的 Observe 读取
- HasReceived 与 Empty 的区别
- Node 批量 ClearData
- Subscriber Shutdown 后停止接收
- Subscriber 回调运行在协程 Worker，而不是 RTPS 接收线程
- Publisher Shutdown 后停止发送
- Init、重复 Init 和 Clear 状态切换
