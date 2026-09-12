# CMW 风格本地拓扑发现

拓扑发现维护的是“当前有哪些 Node、Publisher、Subscriber，以及它们通过哪些 Channel 连接”，不是 Service RPC 注册中心。

CMW 通过 Fast DDS 广播 ChangeMsg，让多个进程维护一致的拓扑。当前项目先实现进程内版本，保留相同的查询和监听接口，不引入 DDS Participant。

实现位于：

- `config/topology_change.h`
- `discovery/change_bus.h`
- `discovery/manager.h`
- `discovery/specific_manager/node_manager.h`
- `discovery/specific_manager/channel_manager.h`
- `discovery/topology_manager.h`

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

## 与 CMW Fast DDS 拓扑的区别

CMW 使用 Fast DDS 的 Participant、RTPS Writer 和 Reader 广播 ChangeMsg，因此不同进程能够互相发现。

当前实现只有进程内 ChangeBus：

- Join/Leave 在同一个进程内立即可见。
- 监听回调同步触发。
- 不进行跨进程广播。
- 不创建 DDS Participant。
- 不包含大段有向图序列化协议。

公开查询关系保持一致，后续接入跨进程发现时只需在 ChangeBus/Broadcast 层增加远端 ChangeMsg 的发送和接收。

## 当前边界

当前没有：

- Service Manager
- Server/Client 发现
- Participant 发现
- 跨主机拓扑同步
- Fast DDS 网络广播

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
