# CMW 风格本地拓扑发现

拓扑发现维护的是“当前有哪些 Node、Publisher、Subscriber，以及它们通过哪些 Channel 连接”，不是 Service RPC 注册中心。

CMW 通过 Fast DDS 广播 ChangeMsg，让多个进程维护一致的拓扑。当前项目保留相同的查询和监听接口，并用 RTPS + Protobuf 补齐跨进程广播。

实现位于：

- `config/topology_change.h`
- `discovery/change_bus.h`
- `discovery/manager.h`
- `discovery/specific_manager/node_manager.h`
- `discovery/specific_manager/channel_manager.h`
- `discovery/topology_manager.h`
- `discovery/topology_bridge.h`
- `proto/topology_change.proto`

## 拓扑里的角色

`RoleType` 表示角色类型：

```text
ROLE_NODE
ROLE_WRITER
ROLE_READER
```

CMW 枚举还保留 Server、Client、Participant 值，但当前实现没有 Service 和跨进程 Participant 发现。

`ChangeMsg` 描述一次拓扑变化：

- 变化的角色类型
- 角色 RoleAttributes
- Join 或 Leave
- 变化时间

## NodeManager

NodeManager 维护：

```text
node_id → Node RoleAttributes
```

主要操作：

- `Join(node_attr, ROLE_NODE)`
- `Leave(node_attr, ROLE_NODE)`
- `HasNode(node_name)`
- `GetNodes`
- 添加和删除 Change 监听

Node 创建时，NodeChannelImpl 把自身加入 NodeManager；Node 销毁时离开。

相同 Node ID 不能重复加入。不同 Node 名称会由 GlobalData 分配不同 Node ID。

## ChannelManager

ChannelManager 维护：

```text
channel_id
├── Channel name
├── writers：endpoint_id → RoleAttributes
└── readers：endpoint_id → RoleAttributes
```

一个 Channel 可以对应多个 Writer 和多个 Reader。

Join 和 Leave 使用端点 ID 区分具体 Publisher/Subscriber，因此两个不同 Node 使用相同 Channel 时不会互相覆盖。

主要查询：

- `HasWriter(name)`
- `HasReader(name)`
- `HasChannel(name)`
- `GetWritersOfChannel`
- `GetReadersOfChannel`
- `GetWritersOfNode`
- `GetReadersOfNode`
- `GetChannelNames`
- `GetMsgType`
- `GetWriters` / `GetReaders`

`GetUpstreamOfNode` 和 `GetDownstreamOfNode` 根据 Channel 关系计算：

```text
A 发布 Channel → B 订阅 Channel

B 的上游包含 A 的 Writer
A 的下游包含 B 的 Reader
```

## TopologyManager

TopologyManager 是拓扑单例，同时持有 NodeManager 和 ChannelManager。

它提供：

- `node_manager()`
- `channel_manager()`
- 全局 `AddChangeListener` / `RemoveChangeListener`
- `Shutdown`

NodeManager 和 ChannelManager 共享同一个 ChangeBus。因此无论变化来自 Node 还是 Channel，全局监听者都能收到。

## 跨进程广播

TopologyManager 创建 `TopologyBridge`，通过 Transport 的 RTPS 后端发布和接收
`TopologyChangeProto`。

本地 Join/Leave 的顺序是：

```text
NodeManager/ChannelManager 更新本地表
→ ChangeBus 通知本地全局监听者
→ TopologyBridge 把 ChangeMsg 转成 Protobuf
→ RtpsTransmitter 发送到固定拓扑 Channel
→ 其他进程 RtpsReceiver 收到
→ 转回 ChangeMsg
→ NodeManager/ChannelManager ApplyRemote
→ 通知该进程的拓扑监听者
```

远端应用使用 `ApplyRemote`，只修改表，不再次调用 Broadcast，避免消息在进程间
来回反射。

Bridge 还会检查 RoleAttributes 中的 process_id。Fast DDS 可能把本地 Writer
的消息投递给同进程 Reader，如果 process_id 等于当前进程，就直接忽略。

拓扑广播使用：

- Protobuf 序列化
- Reliable
- Transient Local
- 最近 128 条 ChangeMsg 历史

Transient Local 使稍后启动的进程仍能收到最近拓扑变化。Protobuf 是当前项目的
统一序列化方案，替代 CMW 的自定义 DataStream。

## 变更通知为什么在锁外执行

Join 或 Leave 完成数据表修改后，才复制并执行监听回调。

这样做允许监听回调在收到变化后立即：

- 查询 NodeManager
- 查询 ChannelManager
- 添加新的订阅关系
- 移除其他监听

如果回调在拓扑表锁内运行，它再查询拓扑就会死锁。

ChangeBus 和 Manager 都采用“锁内复制回调，锁外执行”的方式。

## Publisher 和 Subscriber 怎样使用拓扑

Publisher 初始化成功后把 Writer 加入 ChannelManager，关闭时离开。

Subscriber 初始化成功后把 Reader 加入 ChannelManager，关闭时离开。

因此以下接口现在返回真实结果：

```text
Publisher::HasSubscriber()
Publisher::GetSubscribers()

Subscriber::HasPublisher()
Subscriber::GetPublishers()
```

Node 的批量 Observe、ClearData，以及 Publisher/Subscriber 的关闭流程，都和拓扑 Join/Leave 保持一致。

当前进程内 Transport 不需要根据拓扑关系建立连接：所有同 Channel、同类型 Receiver 都在 InProcessBus 中。拓扑仍然用于查询、状态变化和后续跨进程后端启用连接。

## 与 CMW Fast DDS 拓扑的关系

CMW 用 Fast DDS 的 Participant、RTPS Writer/Reader 广播自定义 DataStream。
当前实现完成相同的跨进程发现流程，差异是：

- 使用项目统一的 Protobuf。
- 远端表更新通过 ApplyRemote，不重复广播。
- 以 ChannelManager 的两级哈希表保存 Writer/Reader。
- 没有复制 CMW 的大段有向图序列化协议。

## 当前边界

当前没有：

- Server/Client 发现
- Service RPC 管理器
- 以 Participant Discovery 租约自动清理异常退出的进程
- 完整 Graph 序列化

这些不属于 CMW 当前已经完成的发布订阅主链，因此没有引入。

## 测试覆盖

`tests/topology_test.cpp` 覆盖：

- Node Join/Leave 和重复 Join
- Node 查询与节点列表
- Change 监听、连接删除
- Channel Writer/Reader Join/Leave
- Channel、Writer、Reader 和消息类型查询
- 上下游关系计算
- Node 创建 Publisher/Subscriber 后真实连接查询
- Subscriber/Publisher 关闭后的拓扑清理
- 父子进程之间 Fast DDS Join/Leave 广播
- 远端拓扑表增加和移除 Writer
