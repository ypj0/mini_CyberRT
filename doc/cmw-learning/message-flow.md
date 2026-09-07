# 一条消息的完整过程

普通消息会经过 6 个阶段：接收准备、发布、发现、传输、缓存和协程执行。

按这条路径阅读，可以对照 Node 和 Transport。也可以对照 Discovery 和 Scheduler。

## 启动与节点注册

程序先调用 `Init()`。当前实现会初始化日志和 `GlobalData`。

随后调用 `CreateNode()`。Node 构造 `NodeChannelImpl`，并把节点属性交给 NodeManager。NodeManager 通过 Fast DDS 广播 `ChangeMsg`。

```text
Init()
→ GlobalData

CreateNode()
→ Node
→ NodeChannelImpl
→ NodeManager.Join()
→ 广播 ROLE_NODE 的 JOIN 消息
```

其他进程收到消息后，记录该节点已经加入通信平面。

## 创建发布端和订阅端

### Publisher 初始化

`Node::CreatePublisher()` 调用 `NodeChannelImpl::CreatePublisher()`。创建过程填入主机、进程、节点和 Channel 信息，然后调用 `Publisher::Init()`。

初始化过程如下：

```text
Publisher::Init()
→ Transport::CreateTransmitter()
→ 创建 RTPS 发送端
→ ChannelManager.Join(ROLE_WRITER)
→ 监听 Reader 的加入和退出
```

Publisher 默认可通过 `Publish()` 发送消息。

### Subscriber 初始化

`Subscriber::Init()` 同时准备协程、缓存和 Receiver：

```text
Subscriber::Init()
→ 创建 DataVisitor
→ 创建 CRoutine 任务
→ ReceiverManager.GetReceiver()
→ ChannelManager.Join(ROLE_READER)
→ 监听 Writer 的加入和退出
```

`ReceiverManager<MessageT>` 按 Channel 复用 Receiver。Receiver 的回调只调用 `DataDispatcher::Dispatch()`。

Subscriber 初始化完成后，接收线程和用户回调之间有两层隔离。第一层是 ChannelBuffer。第二层是协程调度器。

## 发布消息

业务代码调用 `Publisher::Publish()`。Publisher 把消息交给 `Transmitter::Transmit()`。`Transmitter` 生成序号，把发送者 ID、序号等信息放入 `MessageInfo`。

```text
Publisher::Publish()
→ Transmitter::Transmit()
→ 生成 seq_num
→ DataStream 序列化
→ RTPS 或 SHM 发送
```

RTPS 路径把字节流复制到 Fast DDS 的 `CacheChange_t`，再写入 `WriterHistory`。

SHM 路径先申请一个可写 Block。该 Block 属于当前 Channel 的 Segment。

发送端把序列化数据和 MessageInfo 写入 Buffer。随后，它释放写锁，再通过 Notifier 发送 `ReadableInfo`。

## 接收消息

RTPS 接收由 Fast DDS 回调推进。ReaderListener 收到新的 CacheChange。随后，它把数据交给 RtpsDispatcher。

Dispatcher 调用序列化层恢复消息对象，再进入 Receiver。

SHM 接收由 ShmDispatcher 的线程推进。线程监听 Notifier，读取 channel_id 和 block_index，再找到 Segment 和对应 Buffer。数据反序列化后进入 Receiver。

两条路径最终都进入 `Receiver::OnNewMessage()`。

## 写入 ChannelBuffer

Receiver 的回调来自 `ReceiverManager`。它调用：

```text
DataDispatcher<MessageT>::Dispatch(channel_id, msg)
```

DataDispatcher 按 `channel_id` 查找一组 `CacheBuffer`。它把消息写入每个仍在使用的 Buffer，再调用 DataNotifier。

```text
Receiver
→ DataDispatcher
→ CacheBuffer::Fill()
→ DataNotifier::Notify()
```

这一步只保存消息并发出通知。Subscriber 的业务回调还没有执行。

## 恢复协程并执行回调

Subscriber 创建 DataVisitor 时，会向 DataNotifier 注册通知。通知回调由 Scheduler 设置，它根据协程 ID 找到目标任务，并把目标任务从 DATA_WAIT 变为可运行状态。

Processor 线程随后恢复协程。协程循环调用 `DataVisitor::TryFetch()`。取到消息后，它执行 Subscriber 的函数对象。

Subscriber 的函数对象先调用 `Enqueue()`，把消息写入 Blocker。之后，它执行用户传入的回调。

```text
DataNotifier
→ Scheduler::NotifyTask()
→ Processor::Resume()
→ CRoutine
→ DataVisitor::TryFetch()
→ Subscriber::Enqueue()
→ 用户回调
```

回调完成后，协程再次调用 `Yield()`。下一次数据到来前，协程保持 DATA_WAIT 状态。

## 完整路径

```text
Publisher::Publish()
→ Transmitter::Transmit()
→ DataStream 序列化
→ RTPS / SHM
→ Receiver
→ DataDispatcher
→ ChannelBuffer
→ DataNotifier
→ Scheduler
→ CRoutine
→ Subscriber 用户回调
```

发布动作运行在调用 `Publish()` 的线程中。RTPS 接收动作运行在 Fast DDS 的回调线程中。SHM 接收动作运行在 ShmDispatcher 自己的线程中。用户回调运行在调度器的 Processor 线程中。

## 接收线程不直接执行用户回调的原因

用户回调可能做图像处理、业务计算或其他耗时操作。接收线程直接运行回调时，后续消息会排队等待，RTPS 回调线程或 SHM 轮询线程也会被占用。

当前设计把接收和业务执行分开：

- 接收线程完成收包、反序列化和写 Buffer。
- Scheduler 决定哪个协程获得 Processor。
- 用户回调在协程中运行。

多个 Subscriber 可以共用一个 Processor 线程。一个协程等待数据时，Processor 可以运行其他协程。

## 源码阅读顺序

按照数据流阅读源码，可以先看下面这些文件：

```text
init.cpp
node/node_channel_impl.h
node/publisher.h
node/subscriber.h
transport/transport.h
transport/transmitter/rtps_transmitter.h
transport/transmitter/shm_transmitter.h
transport/dispatcher/rtps_dispatcher.h
transport/dispatcher/shm_dispatcher.h
discovery/topology_manager.cpp
data/data_dispatcher.h
data/data_visitor.h
croutine/croutine_factory.h
scheduler/policy/scheduler_classic.cpp
```

第一遍只看类型之间的关系和函数调用。第 2 天查看 RTPS、SHM 和 Discovery 的实现。第 3 天查看协程上下文切换和调度队列。
