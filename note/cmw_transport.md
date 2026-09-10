# CMW 风格 Transport

Transport 位于 Publisher/Subscriber 和一个具体传输后端之间。

CMW 的实现同时包含 Fast DDS 和共享内存，并且与自定义序列化、拓扑发现和主动
通知深度关联。当前项目先保留 CMW 的端点接口，实现一套进程内后端，让完整发布
订阅链路可以在不依赖外部 DDS 的情况下测试。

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

当前工厂真正实现的是 `kIntraProcess`。请求 RTPS、SHM 或 HYBRID 时返回
nullptr，而不是悄悄降级成进程内发送，避免业务误以为网络或共享内存已经工作。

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

## 当前 MessageInfo

`MessageInfo` 保存：

- sender_id
- seq_num
- timestamp_ns

sender_id 来自发送端的 Identity；seq_num 由 Transmitter 基类单调递增。
timestamp_ns 字段已保留，具体后端可以在需要时填写。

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
