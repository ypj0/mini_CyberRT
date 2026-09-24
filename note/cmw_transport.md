# CMW 风格 Transport

Transport 位于 Publisher/Subscriber 和一个具体传输后端之间。

CMW 的实现同时包含 Fast DDS 和共享内存，并且与自定义序列化、拓扑发现和主动
通知深度关联。当前项目保留 CMW 的端点接口，实现了进程内、POSIX 共享内存和
Fast DDS RTPS 三个后端。Fast DDS 使用系统开发库 2.11.2。

## 接口结构

```text
Transport
├── CreateTransmitter<MessageT>
└── CreateReceiver<MessageT>

Transmitter<MessageT>
└── Transmit(shared_ptr<MessageT>, MessageInfo)

Receiver<MessageT>
├── Enable / Disable
└── OnNewMessage → MessageListener
```

`Transmitter` 负责：

- 保存发送端 RoleAttributes 和 Identity。
- 递增消息序号。
- 构造 MessageInfo。
- 把消息交给具体传输后端。

`Receiver` 负责：

- 保存订阅端 RoleAttributes。
- 接收消息和 MessageInfo。
- 调用订阅者注册的 MessageListener。

## MessageInfo 为什么不放在业务消息里

发送者、序号和时间属于传输元数据，不属于业务 Protobuf 或业务 C++ 消息。

每次传输时，Receiver 会收到：

```text
shared_ptr<MessageT>
MessageInfo
RoleAttributes
```

这样业务回调不需要修改 Message 类型，也能知道消息来自哪个发送端以及它是该
发送端的第几条消息。

## 当前进程内后端

进程内后端按“消息类型 + channel_id”维护 Receiver 列表：

```text
InProcessBus<MessageT>
└── channel_id → 多个 Receiver weak_ptr
```

Bus 只保存 Receiver 的弱引用。Receiver 调 `Disable()` 时主动移除注册；
即使调用者直接销毁 Receiver，下一次分发也会清理失效弱引用，不会延长对象
生命周期。

Transmitter 发送时：

1. 检查发送端是否启用。
2. 补充 sender_id 和 seq_num。
3. 找到该消息类型、该 Channel 的全部 Receiver。
4. 在 Bus 锁外逐个调用 Receiver 回调。

回调在锁外执行，所以接收回调内部可以继续启停 Receiver，不会与总线的分发锁
形成死锁。

## 为什么按消息类型区分

Channel 名称相同不代表二进制或对象类型相同。

```text
Publisher<int>("topic")
Subscriber<string>("topic")
```

类型不同时不能把 `shared_ptr<int>` 强行交给
`Receiver<std::string>`。当前进程内总线以 `InProcessBus<T>` 模板实例隔离，
天然避免类型混用。

## 与 CMW 后端模式的关系

配置中保留：

- `kRtps`
- `kShm`
- `kHybrid`
- `kIntraProcess`

当前工厂实现：

- `kIntraProcess`：同一进程中的直接对象传递。
- `kShm`：同一主机不同进程之间的 POSIX 共享内存传输。
- `kRtps`：Fast DDS 2.x 的跨进程/跨主机 RTPS 传输。
- `kHybrid`：组合上述三种后端，由接收端消除重复副本。

HYBRID 发送端把同一条消息交给进程内、SHM 和 RTPS 三个后端。这样同进程路径
可以保持零序列化，同主机跨进程可以走共享内存，跨主机仍由 RTPS 完成，不需要
在发送前维护一张可能过期的“所有接收者所在位置”表。

多个后端会让接收端看到副本。`HybridReceiver` 用
`(sender_id, seq_num)` 标识消息，保留最近 256 个标识，只让第一次到达的副本
进入上层回调。三个底层 Transmitter 共用同一个 sender_id，因此去重键稳定。

这个方案发送开销高于单一后端，换来的是关系变化时不需要重新创建发送端。
对延迟或带宽非常敏感的 Channel，仍应显式选择 `kIntraProcess`、`kShm` 或
`kRtps`。

后续接入真实后端不会改变 Publisher 和 Subscriber 使用的模板接口，只需要在
Transport 工厂中增加对应实现。

## 进程内传输的限制

它只解决同一进程中 Node、Publisher 和 Subscriber 的连接与测试：

- 不进行跨进程共享内存映射。
- 不进行 Fast DDS/RTPS 网络传输。
- 不进行序列化和反序列化。
- 不实现 DDS QoS 协商。

业务消息直接以 `shared_ptr<MessageT>` 传递，因此接收者和发送者共享同一个
对象。

## Fast DDS RTPS 后端

RTPS 后端按照 CMW 和 Feishu 文档的结构实现：

```text
Transport 单例
└── 一个进程共享的 RTPSParticipant

RtpsTransmitter<MessageT>
├── RTPSWriter
└── WriterHistory

RtpsDispatcher 单例
├── channel_id + message_type → RTPSReader
├── ReaderHistory
└── RtpsReaderListener
```

同一进程中的所有 RTPS Writer 和 Reader 复用一个 Participant。相同 Channel 和
消息类型只创建一份 RTPS Reader，之后由 RtpsDispatcher 分发给多个 Receiver。

### 发送流程

```text
Publisher 调用 Transmit
→ message::SerializeToHC 生成传输字节
→ 创建 ALIVE CacheChange_t
→ HC 字节写入 serializedPayload
→ sender_id 写入 related_sample_identity 的 GUID 前缀
→ seq_num 写入 related_sample_identity 的 sequence_number
→ WriterHistory::add_change
→ Fast DDS 发送 RTPS DATA
```

业务消息不直接作为 DDS IDL 类型注册，而是作为统一字节载荷放进低层
CacheChange。对应的 topicDataType 使用项目 message_traits 解析出的消息类型
名称，使不同消息类型在 DDS 发现阶段保持隔离。

### 接收流程

```text
Fast DDS 收到 CacheChange
→ RtpsReaderListener::onNewCacheChangeAdded
→ 复制 serializedPayload
→ 从 WriteParams 恢复 sender_id 和 seq_num
→ 从 ReaderHistory 删除已处理 change
→ RtpsDispatcher 按 Channel + 消息类型查找 Receiver
→ message::ParseFromHC 恢复 MessageT
→ Receiver::OnNewMessage
→ Subscriber 回调 / Blocker
```

ReaderListener 在回调前复制 payload，在回调后从 ReaderHistory 删除 change，
避免历史缓存持续增长。

### 为什么使用 CacheChange 和 WriteParams

Fast DDS 的低层 RTPS API 用 `CacheChange_t` 表示一条待发送或已接收数据。

`serializedPayload` 保存业务 HC 字节；`WriteParams` 保存 RTPS 附加信息。CMW 把
发送者 ID 和业务序号写入 `related_sample_identity`，接收端从同一位置恢复，
不修改业务 Message 类型。

### 一个 Participant 和多个 Dispatcher Reader

一个 RTPSParticipant 可以创建多个 RTPSWriter 和 RTPSReader。

因此 Transport 只需要维护进程级 Participant，不同 Channel 创建自己的
Writer/Reader；RtpsDispatcher 让同一进程中的多个 Receiver 共享底层 Reader，
减少重复的 DDS 端点。

### QoS 映射

当前把项目 QoS 映射到 Fast DDS：

- Reliable / Best Effort → `m_reliability`
- Volatile / Transient Local → `m_durability`
- Keep Last / Keep All 和 depth → `TopicAttributes::historyQos`
- Writer/Reader endpoint reliability 和 durability

Writer 和 Reader 必须使用相互兼容的 reliability 和 durability，否则 Fast DDS
不会匹配端点。

### 资源清理

关闭 RTPS 端点时按以下顺序处理：

```text
Receiver Disable → 移除 Dispatcher listener
Transmitter Disable → RTPSDomain::removeRTPSWriter → 释放 WriterHistory
Dispatcher Shutdown → removeRTPSReader → 释放 ReaderHistory/Listener
Transport Shutdown → removeRTPSParticipant
```

先删除 RTPS 实体，再释放其 History 和 Participant 引用，避免 Fast DDS 仍持有
失效指针。

### RTPS 测试

`tests/rtps_transport_test.cpp` 包含：

- 同进程 RawMessage 发送和接收
- HC payload 正确恢复
- WriteParams 中 sender_id 和 seq_num 正确恢复
- fork 后父子进程分别创建 RTPS 端点的跨进程通信
- Fast DDS 发现完成后自动匹配和发送

## 共享内存后端

共享内存后端使用与普通消息相同的 message_traits 接口：

```text
Publisher Publish
→ message::SerializeToHC
→ 写入 POSIX 共享内存环形队列
→ 命名信号量唤醒 ShmReceiver
→ message::ParseFromHC
→ Receiver 回调
```

因此它使用的是项目已经选定的 Protobuf/RawMessage 序列化体系，而不是 CMW 的
自定义 DataStream。

### 共享内存布局

每个 Channel 和消息类型组合对应一个独立的 POSIX 共享内存段：

```text
ShmHeader（64 字节）
ShmSlot[8]（每个槽的描述和消息元数据，共 8 × 64 字节）
SlotPayload[8]（每槽最大 1 MiB）
```

ShmHeader 保存：

- 已完整发布的消息总数 write_sequence
- magic 和 version
- 槽数量与单槽容量

每个 ShmSlot 保存：

- 当前槽最后发布的 sequence
- sender_id
- message_seq
- timestamp_ns
- payload_size

消息正文按 sequence 对槽数量取模，循环写入 8 个槽。发送方持有排他 `flock`
完成以下顺序：

1. 读取最新 write_sequence，计算下一条 sequence 和目标槽。
2. 清空目标槽的 sequence 标记，写入元数据和完整 HC 字节。
3. 更新目标槽 sequence 和全局 write_sequence。
4. 释放文件锁，对命名信号量执行一次 `sem_post`。

读取方持有共享 `flock` 复制一条完整消息，因此不会与发送方同时访问同一块
共享内存。多个 Receiver 可以同时持有共享锁，各自保存自己的读取序号。

读取序号落后超过 8 条时，旧消息已经被循环覆盖。ShmReceiver 会把游标跳到
当前仍保留的最旧 sequence，继续读取；它不会返回一条被覆盖一半的数据。

`flock` 由内核绑定到打开的文件描述，进程异常退出时会自动释放，不会因为某个
发送进程持锁崩溃而永久锁死一个 Channel。

### 为什么共享内存保存的是字节而不是对象

不同进程拥有不同的虚拟地址空间，一个进程中的 `shared_ptr<MessageT>` 地址
在另一个进程中无效。

共享内存只能传递普通字节，因此发送前必须序列化，接收后必须重新构造对象。
进程内后端可以直接共享 `shared_ptr`，但共享内存后端不能这样做。

### 队列与通知

共享内存段保存最近 8 条消息，每条最大 1 MiB。Receiver 首次 Enable 时把
游标放在当前最新消息之后，所以建立订阅之前写入的数据不会回调给新的订阅者。
需要保留更多历史消息时，由 Subscriber 的 Blocker 负责。

发送方写完后通过命名信号量通知 Receiver，Receiver 使用 `sem_timedwait`
等待。正常情况下无需固定间隔轮询，收到通知后立即读取共享队列；100ms 超时
只作为通知异常时的安全兜底。

共享内存名称由 `channel_id` 和消息类型共同生成，因此同一 Channel 的不同消息
类型不会互相解析。

CMW 原版通过全局 Indicator 保存 `ReadableInfo`，由 Dispatcher 再定位 Channel
和 Block。本项目让通知与具体 Channel 的共享段直接关联，减少了所有 Channel
争用一张全局通知表的问题。原版会按消息大小动态创建不同数量的 Block；本项目
固定为 8 个 1 MiB 槽，在容量上限内不需要重新创建共享段，也没有重映射窗口。

### 跨进程生命周期

共享内存对象由系统 `/dev/shm` 管理，进程退出后名称可能继续存在。Transmitter
和 Receiver 销毁会关闭映射，但不会自动删除共享对象；需要清理时调用
`shm::RemoveSegment<MessageT>(channel_id)`。它会同时删除共享内存段和对应
的命名信号量。调用时必须保证该 Channel 没有仍在运行的发送方和接收方，否则
后续打开者会连接到新创建的对象，而旧进程仍持有旧对象。

### 共享内存测试

`tests/shm_transport_test.cpp` 包含：

- fork 子进程创建 ShmReceiver。
- 父进程通过 ShmTransmitter 发布 RawMessage。
- 验证子进程解析并收到完整字符串。
- 超过最大尺寸的消息被拒绝。
- 连续发布多条消息时按顺序收到环形队列中的所有保留消息。
- sender_id、消息序号和 timestamp_ns 完整穿过共享内存。
- 慢 Reader 能识别旧消息已被覆盖，并跳到仍保留的最旧 sequence。

## 当前 MessageInfo

`MessageInfo` 保存：

- sender_id
- seq_num
- timestamp_ns

sender_id 来自发送端的 Identity；seq_num 由 Transmitter 基类单调递增。
共享内存后端在发送时把 sender_id、seq_num 和 timestamp_ns 一起写入槽描述，
接收端恢复为 `MessageInfo`。

## 测试覆盖

`tests/in_process_transport_test.cpp` 覆盖：

- 发布者创建和消息发送
- 接收者回调和 MessageInfo
- 同一 Channel 多个 Receiver
- Receiver Disable 后停止接收
- Transmitter Disable 后停止发送
- 不同 Channel 隔离
- 不同消息类型隔离
- 空回调、无 Channel ID 和未实现后端拒绝创建
- Receiver 没有 Disable 时释放不会泄漏弱引用

`tests/shm_transport_test.cpp` 覆盖跨进程共享内存发布、环形队列、元数据、
覆盖检测和消息尺寸限制。

`tests/rtps_transport_test.cpp` 覆盖同进程和跨进程 RTPS 发布订阅。

`tests/hybrid_transport_test.cpp` 覆盖同一消息从多个底层后端到达时只触发一次
上层回调。
