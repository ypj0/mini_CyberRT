# CMW 架构设计

CMW 是一个参考 Apollo CyberRT 架构设计的 C++ 发布订阅通信项目。它保留了 CyberRT 的核心通信思路，重点实践 Node、发布订阅、Channel、Transport、服务发现、数据缓存和协程调度。

这份文档按“整体架构、发布订阅模块、服务发现模块、常见问题”整理，内容可以直接用于项目介绍和面试复述。

## 1. 整体架构

### 面试时可以直接这样讲

> 我这个项目参考了 Apollo CyberRT 的核心设计，实现了一个 C++ 发布订阅通信中间件。项目范围集中在 CyberRT 最有代表性的通信部分，用来学习现代 C++ 的工程写法。
>
> 整体可以分成几层。最上层是 Node，一个 Node 可以创建和管理多个 Publisher、Subscriber。下面通过 Transport 屏蔽 RTPS 和共享内存两种传输方式。服务发现负责维持节点、Writer、Reader 和 Channel 的关系。接收端收到消息后，会把它放进 ChannelBuffer，再由调度器唤醒对应的协程执行 Subscriber 回调。
>
> 一条消息从 Publisher 发出后，先经过 Transmitter 序列化，再根据通信方式进入 Fast DDS 或共享内存。接收端完成反序列化后，会先把消息写入缓存，然后通过 DataVisitor 通知调度器。最终由 CRoutine 执行业务回调。
>
> 这个项目主要体现了几件事：用抽象接口隔离传输方式，用 Channel 解耦发布方和订阅方，用拓扑发现维护动态连接，再把网络接收和用户回调分开执行。

![CMW 整体架构](assets/architecture-overview.svg)

整个项目可以分成控制面和数据面。控制面解决“谁在发布、谁在订阅、它们有什么关系”，对应 Node 和 Discovery。数据面解决“消息怎么序列化、怎么发送、怎么接收和交给谁处理”，对应 Transport 和发布订阅模块。

基础库为这两部分提供通用的数据结构、并发工具、日志和时间能力。这样上层逻辑可以专注通信，底层实现又能复用。

### 当前实现的重点

项目主要实现了 Node、发布订阅、RTPS 和 SHM 传输、拓扑发现、ChannelBuffer 和协程调度。CyberRT 中的 Service、Parameter、Timer、Record 和完整工具链没有作为当前重点。

高层 Publisher 和 Subscriber 默认使用 RTPS。共享内存通过 Transport 显式指定。项目中保留了 INTRA、HYBRID 等模式定义，但自动选择传输方式的逻辑还没有完整实现。

## 2. 发布订阅模块

![发布订阅接收分发架构](assets/publish-subscribe.svg)

发布订阅模块把业务对象和底层传输接口分开。Node 负责组织通信角色，Publisher 负责表达发布关系，Subscriber 负责表达订阅关系。真正发送和接收时，再由 Transmitter、Receiver 和 Dispatcher 完成各自的工作。

Channel 是发布方和订阅方共同使用的逻辑主题。业务代码填写 Channel 名称，项目再把它映射成内部的 `channel_id`。发布和订阅关系、RTPS 的 Topic、共享内存的 Segment，以及 Dispatcher 的查找，都会围绕同一个 Channel 展开。

发送端通过 Transport 创建 Transmitter。具体对象可能是 `RtpsTransmitter`，也可能是 `ShmTransmitter`。Publisher 保存的是统一的 Transmitter 接口，消息的具体序列化和发送由子类完成。

接收端通过 Transport 创建 Receiver。Receiver 在 Enable 时把自己的回调注册到对应的 Dispatcher，同一 Channel 可以有多个 Receiver。RTPS 和 SHM 各自维护一个进程级 Dispatcher，用来管理同一传输方式下的多个 Channel 和 Receiver。

数据到达后，具体 Dispatcher 会根据 Channel 找到 `ListenerHandler`，然后依次调用注册的回调。回调中完成 Message 的反序列化，再把消息交给 Receiver。Receiver 的 `OnNewMessage()` 最终进入上层注册的消息回调。

在高层的 Subscriber 流程中，Receiver 把消息交给 DataDispatcher。DataDispatcher 把消息写入 ChannelBuffer，再通知 DataVisitor。调度器收到通知后恢复对应协程，协程从缓存中取消息并执行 Subscriber 回调。网络接收线程和业务回调因此分开运行。

## 3. 服务发现模块

![服务发现架构](assets/service-discovery.svg)

服务发现模块解决的是通信角色之间的关系维护。发布订阅只根据 Channel 工作，但它仍然需要知道某个 Channel 上有哪些 Writer 和 Reader。Discovery 负责把这些角色找出来，并把加入、退出变化同步到其他进程。

每个进程只有一个 TopologyManager。它统一管理 NodeManager 和 ChannelManager，同一进程里的多个 Node 共用这套本地拓扑。NodeManager 管理 Node 本身，ChannelManager 管理 Writer、Reader、Channel 和节点之间的关系。

ChannelManager 同时保存两类信息。一类是按照 Channel 和 Node 建立的角色仓库，用来查询发布方和订阅方。另一类是有向图，顶点是 Node，边是 Channel，方向从 Writer 所在 Node 指向 Reader 所在 Node。

Node、Publisher、Subscriber 加入或退出时，会生成 `ChangeMsg`。Node 的变化通过 `node_change_broadcast` 广播，Writer、Reader 的变化通过 `channel_change_broadcast` 广播。两个广播通道都由 RTPS 提供，因此同一主机和不同主机都能使用同一套发现流程。

其他进程收到变更后，会更新本地的 Node 仓库、角色仓库和拓扑图。更新完成后再发出通知，Publisher 和 Subscriber 根据变化启用或关闭对应的 Transmitter、Receiver。

服务发现统一使用 RTPS，是因为它需要在双方尚未建立通信时找到对方，也要覆盖跨主机场景。发现消息数量少，RTPS 的开销可以接受。同机业务消息量大，才更适合使用共享内存。

## 4. 常见问题速答

### Q1：Channel 体现在哪里？

Channel 是发布订阅的逻辑主题。用户填写 `channel_name`，内部转换成 `channel_id`，后续用于拓扑登记、RTPS Topic、SHM Segment 和 Dispatcher 查找。

### Q2：Transport 的作用是什么？

Transport 是通信层的统一入口，负责创建 Transmitter 和 Receiver，并管理 Participant、Dispatcher 等共享资源。它不负责实际发送消息。

### Q3：消息发送由谁完成？

由具体的 Transmitter 完成。Publisher 保存 `Transmitter` 基类接口，运行时调用到 `RtpsTransmitter` 或 `ShmTransmitter`。

### Q4：序列化在哪里完成？

在具体 Transmitter 中完成。RTPS 和 SHM 各自用 `DataStream` 把 Message 写成字节流，再交给各自后端。

### Q5：Writer 和 Reader 就是 Publisher 和 Subscriber 吗？

它们表达的是发布侧和订阅侧角色。Publisher 注册为 Writer，Subscriber 注册为 Reader。底层 RTPS 中还会对应到 RTPSWriter 和 RTPSReader。

### Q6：Dispatcher 和 DataDispatcher 有什么区别？

Dispatcher 是传输层分发器，负责按 Channel 调用 Receiver 回调。DataDispatcher 是上层数据分发器，负责把消息写进 ChannelBuffer 和 DataVisitor。

### Q7：为什么每个进程有两个 Dispatcher 单例？

RTPS 和 SHM 使用不同的数据来源和分发线程。它们各自管理一组 Channel 和 ListenerHandler，所以分别维护 `RtpsDispatcher` 和 `ShmDispatcher`。

### Q8：NodeManager 和 ChannelManager 为什么分开？

Node 和通信角色的生命周期不同。NodeManager 只管 Node，ChannelManager 管 Writer、Reader、Channel 和拓扑图，职责更清楚。

### Q9：为什么不直接用 Writer 到 Reader 画图？

Writer 和 Reader 数量多，容易形成多对多关系。用 Node 做顶点、Channel 做边，更适合表达模块依赖。具体 Writer 和 Reader 放在角色仓库中查询。

### Q10：为什么服务发现使用 RTPS，同机也不用 SHM？

服务发现要在通信关系建立前找到对方，还要覆盖跨主机。SHM 依赖已知的 Channel、共享内存名称或 Segment，无法承担最初的发现。发现消息数量少，统一使用 RTPS 更简单。

### Q11：Node 属于发布订阅还是服务发现？

Node 是发布订阅架构中的应用组织单元，一个 Node 可以管理多个 Publisher 和 Subscriber。服务发现再把 Node 作为拓扑图的顶点。

### Q12：为什么用户回调不在接收线程中直接执行？

接收线程需要尽快处理后续数据。项目先把消息写入缓存，再由调度器恢复协程执行用户回调，避免业务耗时阻塞 RTPS 回调线程或 SHM 轮询线程。

### Q13：当前项目是否实现了自动 HYBRID 传输？

没有完整实现。当前高层发布订阅默认使用 RTPS，共享内存需要显式指定。项目保留了 HYBRID 和 INTRA 的模式定义，自动选择逻辑属于后续扩展。
