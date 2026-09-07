# CMW 项目学习文档

这组文档用于准备 CMW 项目的 C++ 面试。第 1 天先建立整体结构，第 2 天进入通信实现，第 3 天整理协程调度、基础库和面试回答。

## 资料依据

项目说明以 `/home/ypj/cmw_source/cmw` 中的源码为准。CyberRT 源码和飞书文档用于理解设计来源，不能代替当前实现。

| 资料 | 用途 |
| --- | --- |
| `/home/ypj/cmw_source/cmw` | 判断当前代码实现了什么 |
| `/home/ypj/cmw_source/CyberRT` | 对照 CyberRT 的模块划分和设计 |
| `/home/ypj/mini_CyberRT/doc/cyberrt_analysis_from_feishu.md` | 补充作者对设计思路的说明 |

源码和文档有时描述的范围不同。文档会介绍 CyberRT 的完整设计，CMW 只实现了其中一部分。讲解项目时，要以 CMW 源码为准。

## 三天安排

| 时间 | 学习内容 | 完成标准 |
| --- | --- | --- |
| 第 1 天 | 项目定位、整体结构、模块职责和消息流 | 能在 2 分钟内讲清项目用途和主要过程 |
| 第 2 天 | 序列化、Discovery、Transport、RTPS 和 SHM | 能说明消息如何被发现、发送和接收 |
| 第 3 天 | DataVisitor、ChannelBuffer、协程、调度器和基础库 | 能解释并发模型、设计取舍和实现边界 |

## 第 1 天阅读顺序

1. [项目定位与参考关系](project-positioning.md)
2. [整体架构](architecture-overview.md)
3. [一条消息的完整过程](message-flow.md)
4. [面试表达](interview-pitch.md)

## 第 1 天完成标准

学习完 4 篇文档后，你应能完成下面几项任务：

- 说明 CMW 的用途和实现范围。
- 画出应用层、通信层、发现层、缓存层、调度层和基础库之间的关系。
- 说明 Node、Publisher 和 Subscriber 的职责。
- 说明 Transport、Dispatcher 和 Discovery 的职责。
- 说明 DataVisitor 和 Scheduler 的职责。
- 讲清一条消息从 `Publish()` 到 Subscriber 回调的过程。
- 区分 CyberRT 的设计和 CMW 当前已经实现的代码。
