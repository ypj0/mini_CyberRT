# 项目定位与参考关系

CMW 是一个 C++ 发布订阅通信项目。它参考了 Apollo CyberRT 的架构，把学习重点放在通信、拓扑发现、数据缓存和协程调度。

项目没有复制 Apollo 的全部业务功能。

## 项目要解决的问题

机器人程序常需要把传感器数据传给其他模块。其他分布式程序也有相同需求。

如果模块之间直接调用，发布方和接收方会互相依赖。传输方式也很难替换。

CMW 提供以 Channel 为中心的使用方式。Publisher 把消息发布到 Channel，Subscriber 订阅 Channel。双方不需要保存对方的函数地址，也不需要直接处理网络或共享内存。

项目重点解决 4 个问题：

- 用统一接口创建发布端和接收端。
- 把消息转换成可传输的字节流。
- 让不同进程或不同主机找到彼此。
- 把收到的数据送到正确的回调执行位置。

## CyberRT 的参考作用

CyberRT 是 Apollo 的开源运行时框架。它面向自动驾驶场景，除了通信功能，还包含组件、服务、参数、记录回放、调度器和开发工具。

CMW 从 CyberRT 中取出了主要通信过程：

```text
Node 和角色
→ Transport 抽象
→ RTPS 或共享内存
→ 拓扑发现
→ 数据缓存
→ 协程和调度器
```

`cmw/discovery` 对应 CyberRT 的 `cyber/service_discovery`。CMW 用自己实现的 `DataStream` 完成序列化，CyberRT 则主要通过消息协议和代码生成完成这一部分。

## CMW 当前实现的范围

| 模块 | CMW 当前内容 |
| --- | --- |
| 应用接口 | Node、Publisher 和 Subscriber |
| 序列化 | DataStream、Serializable 和 SERIALIZE |
| 通信 | Transport、Transmitter、Receiver 和 Dispatcher |
| 传输后端 | Fast DDS RTPS 和自定义 SHM |
| 发现 | TopologyManager、NodeManager、ChannelManager 和有向图 |
| 数据分发 | DataDispatcher、ChannelBuffer、CacheBuffer 和 DataVisitor |
| 执行模型 | CRoutine、SchedulerClassic、Processor 和 ClassicContext |
| 基础库 | 队列、锁、对象池、线程池、信号槽、时间和日志 |

CyberRT 还提供 Service、Parameter、Timer 和 Record 等模块。它也包含 IO 与开发工具。

CMW 当前没有把这些模块作为学习重点。

## 文档与源码的差异

飞书文档站在 CyberRT 的完整设计上讲解。阅读时要区分设计模型和当前代码。

| 方面 | CyberRT 的完整设计 | CMW 当前源码 |
| --- | --- | --- |
| 传输模式 | INTRA、SHM、RTPS 和 HYBRID 动态选择 | 主要实现 RTPS 和 SHM |
| 高层默认后端 | 根据对端关系选择 | Publisher 和 Subscriber 默认使用 RTPS |
| SHM 入口 | 可随通信方式自动选择 | 需要直接通过 Transport 指定 `OptionalMode::SHM` |
| 调度器 | 多种策略 | 主要实现 Classic，Choreography 代码处于注释状态 |
| 消息系统 | Protobuf 和代码生成 | 自定义 `DataStream` |

`OptionalMode` 中保留了 `HYBRID` 和 `INTRA` 枚举。当前 `Transport` 的主要实现只有 SHM 和 RTPS 分支。面试时不能说 CMW 已经完成自动混合路由。

## 如何说明项目定位

面试中可以采用下面的说法：

> CMW 是我参考 CyberRT 架构实现的学习型通信中间件。我抽取了节点发布订阅、拓扑发现、RTPS 与共享内存、数据缓存和协程调度这些核心部分，没有复制 Apollo 的完整运行时功能。

接着说明取舍：

> 当前重点验证通信和调度设计。高层发布订阅默认走 RTPS，共享内存通过 Transport 层显式使用。HYBRID 和 INTRA 保留了模式定义，自动选择逻辑还没有覆盖完整。

这种说明与实际代码一致。面试官继续追问时，也有明确的回答范围。

## 项目能体现的 C++ 能力

项目用到模板、智能指针、RAII 和回调对象。这些内容用于表示消息、管理资源和接收回调。

并发部分包含原子操作、锁、信号槽、线程池和对象池。通信执行部分包含共享内存和用户态协程。每个主题都能和具体代码对应。

回答时先说明代码中的使用位置，再说明原因。没有做过的性能测试不要补数字。
