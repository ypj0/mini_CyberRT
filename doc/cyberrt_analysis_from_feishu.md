# CyberRT 剖析文档

> 来源：<https://my.feishu.cn/docx/ToixddPS6oCXqbxmJpjcL5ntnHb>  
> 作者：Timer · 页面显示最后修改：5月26日  
> 本地副本说明：正文和表格从已登录浏览器中逐屏提取，图片为页面原位置的本地截图。

## 前言

❤️此项目为兴趣使然，如果文档中有什么问题，欢迎大家直接评论

  - 如何联系我：

  - 微信：13699648817

  - 如果有帮助到大家，随缘赞助UP主一杯咖啡，这样UP主会更有动力更新哦！！！！！！

![图 1](assets/cyberrt_analysis/image_001.png)

![图 2](assets/cyberrt_analysis/image_002.png)

## 1.CyberRT是什么

### 1.1 ROS1 VS ROS2

- ROS2 引入了DDS

- ROS1 需要Master节点来管理通信

[ROS 和 ROS2 架构和通信_ros2 远程操作 框架-CSDN博客](https://blog.csdn.net/qq_28087491/article/details/119053810)

> 文章浏览阅读5.7k次，点赞10次，收藏50次。本文深入解析ROS架构的OS层、中间层和应用层，重点讲解了话题、服务通信、参数管理以及ROS2的DDS架构、通信模型。还介绍了RPC概念和其在ROS中的应用，以及ROS2与ROS在系统设计和通信技术上的差异。

发布订阅模型：

![图 3](assets/cyberrt_analysis/image_003.png)

ROS2 软件架构

![图 4](assets/cyberrt_analysis/image_004.png)

### 1.2 DDS

Data Distribution Service，也就是数据分发服务，2004年由对象管理组织OMG发布和维护，是一套专门为实时系统设计的数据分发/订阅标准

[2. Library Overview](https://fast-dds.docs.eprosima.com/en/latest/fastdds/library_overview/library_overview.html)

> Several key elements for communication are defined in the DDS layer of Fast DDS . The user will create these elements in their application, thus incorporating DDS application elements and creating a d

![图 5](assets/cyberrt_analysis/image_005.png)

DDS软件架构：

从上往下分为三个层级：DDS层、RTPS层、Transport层

可以看见 `FastDDS` 现在的架构有四层 `Application` `DDS` 层、 `RTPS` `Transport`

- `DDS` 层是对 `RTPS` 层的抽象，可以看见 `DDS` 层里有很多角色，如： `Publisher` `Subscriber` `DataWriter` `DataReader` `Topic` `DomainParticipant` 等，反而搞得很复杂

- `RTPS` 层相对而言比较清晰简单 `RTPSWriter` 用于发送数据， `RTPSReader` 用于读取数据， `RTPSParticipant` 用于区分不同进程

- `Transport` 层则为底层通信实现，可以看见它支持 `udp` `tcp` `shm` 三种通信方式

![图 6](assets/cyberrt_analysis/image_006.png)

- `FastDDS` 的早期版本其实不叫 `FastDDS`，而是直接叫 `Fast-Rtps`，意味着早期并没有实现 `DDS` 协议，并且不支持 `shm`，只支持网络通信， `CyberRt` 使用的就是以前这种只支持网络通信的版本作为不同主机之间的通讯协议，因此对于同主机之间不同进程的通信， `CyberRt` 内部自己实现了基于共享内存的通信方式。

FastRTPS官网：

[Getting Started ¶](https://fast-rtps.docs.eprosima.com/en/v1.9.4/introduction.html)

> At the top of RTPS, we find the Domain, which defines a separate plane of communication. Several domains can coexist at the same time independently. A domain contains any number of Participants, eleme

![图 7](assets/cyberrt_analysis/image_007.png)

### 1.3 CyberRT

源码地址：

[GitHub - storypku/CyberRT: Apollo CyberRT framework for Autonomous Driving](https://github.com/storypku/CyberRT)

源码层级：

![图 8](assets/cyberrt_analysis/image_008.png)

CyberRT软件架构：

![图 9](assets/cyberrt_analysis/image_009.png)

数据传输：在一个分布式计算系统中，根据两个节点间的位置关系需要使用不同的传输方式。

- INTRA：如果是同进程的，因为在同一地址空间，直接传指针就完了。
- SHM（Shared memory）：如果是同一机器上但跨进程的，为了高效可以使用共享内存。
- RTPS：如果是跨设备的，那就老老实实通过网络传输。
- HYBRID：框架需要根据节点间关系选择合适的传输后端。

![图 10](assets/cyberrt_analysis/image_010.png)

源码架构：

![图 11](assets/cyberrt_analysis/image_011.png)

可以把CyberRT拆分为两个部分

- 分布式通信

- 协程计算框架

## 2.如何学习CyberRT源码

### 2.1 cpp前置知识

- cpp基础语法

[黑马程序员匠心之作|C++教程从0到1入门编程,学习编程不再难_哔哩哔哩_bilibili](https://www.bilibili.com/video/BV1et411b73Z/?spm_id_from=333.337.search-card.all.click&vd_source=1325a6af2d360c06e8e0c5e177802b1b)

> 黑马程序员匠心之作|C++教程从0到1入门编程,学习编程不再难共计314条视频，包括:01 课程安排、02 第一个C程序-C书写HelloWorld、03 程序的注释-单行注释和多行注释等，UP主更多精彩视频，请关注UP账号。

- cpp进阶

![图 12](assets/cyberrt_analysis/image_012.png)

- 数据结构

[DSACPP](https://dsa.cs.tsinghua.edu.cn/~deng/ds/dsacpp/)

> DSACPP

- cpp11 新特性

  - 智能指针

  - 移动语义： `std::move`

  - 原子变量，CAS操作（无锁同步）

  - Lambda表达式 , `std::functon` 可调用对象

  - 并发与多线程相关： `std::thread, std::mutex, std::lock_guard`

  - `SFINAE` 特性（模板进阶）"Substitution Failure Is Not An Error"

- 设计模式

  - 工厂模式

  - 单例模式

  - 观察者模式

- 编译链接

  - Makefile

  - g++/gcc 编译

### 2.2 CyberRT源码文件夹

第一步：从基础库入手，读懂源码并仿写

![图 13](assets/cyberrt_analysis/image_013.png)

第二步：编译FastRTPS，跑通FastRTPS

我使用的源码版本为：2.12.0

文档地址：

[Previous end-of-life versions ¶](https://fast-dds.docs.eprosima.com/en/2.14.x/notes/previous_versions/previous_versions.html)

> Note This release upgrades the following Fast DDS dependencies: Fast CDR v2.0.0 Fast DDS-Gen v3.0.1 Please, read also the release notes of Fast DDS-Gen v3.0.0 to be aware of every possible break in th

编译文档：

[1. Linux installation from binaries ¶](https://fast-dds.docs.eprosima.com/en/2.14.x/installation/binaries/binaries_linux.html)

> foonathan_memory_vendor , an STL compatible C++ memory allocator library . fastcdr , a C++ library for data serialization according to the CDR standard ( Section 10.2.1.2 OMG CDR ). fastrtps , the cor

编译安装的过程在上面的官网已经说得十分明白，我在这里说几个编译安装过程中可能遇到的 `BUG`

- 编译 `FastDDS` 所需的 `Cmake` 版本较高，请先升级 `Cmake` 版本

- 在安装 `Foonathan memory` 这个库时，可能会出现如下问题

![图 14](assets/cyberrt_analysis/image_014.png)

- 这里是 `cmake` 找到了 `Foonathan memory` 这个库，从而不会去编译源码，导致安装失败，原因在于如果你的主机里安装了 `ROS2` `ROS2` 里有 `Foonathan memory` 相关的 `cmake` 文件，而 `ROS2` 里的这个库实际上是个空壳子。为了解决这个问题，只需要在编译 `Foonathan memory` 时先去把 `ROS2` 的环境变量注释了，一般来说是在`.bashrc` 中，把下面的环境变量注释即可，编译完成后再解除注释

![图 15](assets/cyberrt_analysis/image_015.png)

- 在编译完成 `FastDDS` 后可以去跑一下 `example` 下的 `demo`，官方给出的编译方式似乎有点问题，请按照下面这篇博文去做：

- 主要的原因就在： `cmake .. -DCMAKE_PREFIX_PATH=~/Fast-DDS/install/` 这里 `Cmake` 编译时需要加一个路径参数

![图 16](assets/cyberrt_analysis/image_016.png)

### 2.3 魔改源码

我修改后的源码如下：

[https://gitee.com/yang_lian/cmw](https://gitee.com/yang_lian/cmw)

## 3.通信架构

![图 17](assets/cyberrt_analysis/image_017.png)

- 序列化模块：序列化模块负责将用户自定义的数据结构转换为可传输的二进制格式，并支持反向解析。本模块采用嵌入式序列化方案，用户仅需定义C++数据结构体并通过标准化宏调用即可完成序列化操作。该方案支持C++基本数据类型（如int、float）以及STL容器（如vector、map）

- 发布订阅系统：发布-订阅系统是本设计中分布式通信中间件的核心模块之一，负责实现节点间高效、解耦的通信。该系统采用基于消息驱动的架构，由发布者、订阅者和消息代理三个部分组成。发布者负责发布特定主题（Channel）的消息，订阅者则订阅感兴趣的主题，消息代理充当中枢，接收并转发发布者的消息至对应的订阅者。在分布式系统中，节点间的通信可能涉及不同的网络环境，如同一主机内的通信与跨主机的通信。针对这一问题，当节点位于同一主机时发布订阅框架会优先选择共享内存进行通信，这样可以避免网络协议栈的开销，从而实现更低延迟的通信；而当节点位于不同主机时，框架则采用基于FastRTPS网络通信方式。在多层次的网络架构中，通信方式会根据实际情况动态选择，确保在不同环境下都能够提供高效的通信服务。

- 服务发现机制：在点对点通信中，节点需要了解目标节点的信息以建立通信连接。为解决这一问题，设计了动态拓扑发现机制，节点间的连接信息通过有向图进行维护。每当节点加入或退出通信平面时，它会广播自身的信息，其他节点根据这些信息动态更新拓扑结构

- 高性能基础库：为满足分布式通信中间件对基础功能的需求，设计了一个高性能基础库，涵盖了数据结构、线程同步机制以及设计模式等多种基础功能。该库提供了如无锁队列、无锁哈希表、线程池、目标池等关键模块

- 日志库：日志库用于记录中间件在运行过程中不同级别的日志信息，支持输出至文件和控制台。该日志库基于C++的ofstream类实现文件写入，并定义了一组宏：log_debug、log_info、log_warn、log_error、log_fatal，分别对应不同的日志级别，方便用户在代码中输出相应的日志信息，帮助调试和运行时问题定位。

### 3.1 序列化

该机制的核心组件为DataStream模块，如图所示，此模块负责将数据结构转换为二进制流并完成存储与解析任务。DataStream内部使用基于C++ STL的 `std::vector<char>` 容器作为缓冲区（buffer），每个元素占用1字节，支持动态长度调整。序列化过程通过write函数和重载的>>操作符将数据写入缓冲区，反序列化则通过read函数和重载的<<操作符从缓冲区读取数据。利用C++函数重载特性，DataStream能够处理多种数据类型的读写操作。模块中定义了一个pos变量，用于记录缓冲区的当前读写位置：数据写入时，pos根据写入字节数增加；数据读取时，pos根据读取字节数减少。

![图 18](assets/cyberrt_analysis/image_018.png)

- 对于基本数据类型（如整型、浮点型、字符型等），框架通过预定义的序列化策略实现紧凑存储。每个数据字段在序列化时以1字节的DataType枚举值开头，用于标识数据类型，后接具体值。例如，bool和char类型各占用2字节（DataType 1字节 + 值1字节），int32和uint32占用5字节（DataType 1字节 + 值4字节），int64和uint64占用9字节（DataType 1字节 + 值8字节），float占用5字节，double占用9字节，enum占用5字节。对于字符串等变长类型，序列化时需额外存储长度字段（以int32编码，占5字节），后接实际字符数据（长度可变），以便反序列化时根据长度准确读取数据。具体字段长度和编码格式如表3.1所示。

表3.1 基本数据类型序列化协议

| 字段类型 | 长度（字节） | 底层编码格式 |
| --- | --- | --- |
| bool | 2 | DataType(1) + Value(1) |
| char | 2 | DataType(1) + Value(1) |
| int32 | 5 | DataType(1) + Value(4) |
| int64 | 9 | DataType(1) + Value(8) |
| uint64 | 9 | DataType(1) + Value(8) |
| float | 5 | DataType(1) + Value(4) |
| double | 9 | DataType(1) + Value(8) |
| enum | 5 | DataType(1) + Value(4) |
| string | 可变长度 | DataType(1) +Length(5) + Value(length) |

- 例如现在有三个数据：int a，bool b，float c需要储存，则根据上述协议进行序列化存储后DataStream模块的buffer内存分布如图3.3所示，总共占据12字节的内存大小。

![图 19](assets/cyberrt_analysis/image_019.png)

图3.3 基础数据类型序列化示意图

- 对于C++的STL容器（如std::vector、std::list、std::map、std::set），序列化框架采用递归调用方式处理其元素。以std::vector<T>为例，序列化时首先写入1字节的DataType字段和5字节的Length字段（表示元素个数，按int32处理），随后对每个元素根据类型T调用对应的序列化方法。若T为基本类型，则按表3.1的策略处理；若T为复合类型，则继续递归分解。对于std::map<k,v>，序列化时写入DataType和Length字段（表示键值对数量），然后按插入顺序依次序列化每个键k和值v。反序列化时，先读取DataType和Length，再根据Length依次解析每个元素或键值对，重建容器结构。各容器类型的序列化格式如表3.2所示。

表3.2 复合数据类型序列化协议

| 字段类型 | 长度（字节） | 底层编码格式 |
| --- | --- | --- |
| std::vector<T> | 可变长度 | DataType(1) + Length(5) + Value(T + T +T + ...) |
| std::list<T> | 可变长度 | DataType(1) + Length(5) + Value(T + T +T + ...) |
| std::map<k,v> | 可变长度 | DataType(1) + Length(5) + Value((K,V) + (K,V) + ...) |
| std::set<T> | 可变长度 | DataType(1) + Length(5) + Value(T + T +T + ...) |

- 如图3.4所示现在有一个 `std::vector<int>a={1,2}` 的数据结构需要储存，根据上述协议序列化后的DataStream模块的buffer内存分布如图所示，a中的每一个元素都是int32类型，头部写入了类型和长度信息。

![图 20](assets/cyberrt_analysis/image_020.png)

图3.4 复合数据类型序列化示意图

- 针对自定义类，设计了特定的序列化协议。自定义类的序列化格式如表3.3所示。自定义类的序列化结构包括1字节的Type字段（标识自定义类类型）和后续的成员变量数据（长度可变，包含D1 + D2 + D3 + ...）。为实现此功能，自定义类需继承Serializable接口类，并使用SERIALIZE宏重载serialize和unserialize函数。Serializable类声明了serialize和unserialize两个纯虚函数，子类通过继承自动获得这两个接口。SERIALIZE宏接受可变参数（即类的成员变量），在serialize函数中首先写入Type字段，随后递归将所有成员变量写入DataStream的缓冲区。反序列化时，unserialize函数读取Type字段确认类型后，从DataStream的缓冲区依次解析成员变量数据。

表3.3 自定义数据结构序列化协议

| 字段类型 | 字段长度（字节） | 底层编码格式 |
| --- | --- | --- |
| 自定义类 | 可变长度 | Type(1) + Value(D1 + D2 + D3 + ...) |

### 3.2 发布订阅系统

将通信流程明确划分为发布方和订阅方两个独立模块，其通信模型如下图所示。在该架构中，发布方被定义为Transmitter，负责生成并传输数据；订阅方被定义为Receiver，负责接收并处理数据。发布方与订阅方之间无需建立直接交互，数据传输通过共享的通信主题（在本设计中称为channel）得以实现。具体而言，发布方将数据写入指定的channel，而订阅方通过订阅该channel自动获取相关数据。

![图 21](assets/cyberrt_analysis/image_021.png)

在发布方，Transmitter将用户定义的消息（Message）序列化为字节流，随后根据所选通信模式将其传输至网络或共享内存。在订阅方，Receiver通过集成的Dispatcher组件监测新数据的到达。Dispatcher将接收到的字节流反序列化为用户定义的消息格式，并将其传递至Receiver的回调函数以供后续处理。为优化资源利用效率，每个进程仅维护单一的Dispatcher实例，供所有Receiver共享。本设计支持两种通信模式：基于共享内存的同主机通信和基于FastRTPS的网络通信。为确保两种模式操作接口的统一性，在发布-订阅层下抽象出一套通用接口，并通过C++的继承与函数重载机制实现。

![图 22](assets/cyberrt_analysis/image_022.png)

设计了一个中央通信层（Transport），负责创建发布者和订阅者。在发布方，设计了RtpsTransmitter和ShmTransmitter两个类，二者均继承自Transmitter基类。其中，RtpsTransmitter适用于基于FastRTPS的网络通信，而ShmTransmitter适用于基于共享内存的近域通信。在Transmitter类中定义了一系列抽象接口，RtpsTransmitter和ShmTransmitter根据各自通信方式的特点对这些接口进行重载实现。在订阅方，根据底层通信机制的差异，分别设计了RtpsReceiver和ShmReceiver，二者均继承自Receiver基类。与之对应的Dispatcher组件亦分为RtpsDispatcher和ShmDispatcher两种类型，分别适配不同的通信模式。

源码层级：

![图 23](assets/cyberrt_analysis/image_023.png)

### 3.3 通信实体身份标识设计

在上述发布-订阅通信架构中，系统包含多个Transmitter（发布方）和Receiver（订阅方）。这些实体既可能共存于进程节点，也可能分布于不同的进程节点。在这种复杂的分布式环境下，需要对Transmitter和Receiver进行准确且唯一的身份标识。

为此，CyberRT提出了一种基于64位无符号哈希值的身份标识方案。具体实现过程如下：每当创建Transmitter或Receiver实例时，系统利用uuid库生成一个64位唯一标识符。随后，该标识符经过哈希处理，生成一个64位无符号哈希值，命名为Identity，并与对应的Transmitter或Receiver实例关联。

| 名称 | 类型 | 描述 |
| --- | --- | --- |
| Host_name | string | 此字段记录了主机的名称，使进程能够标识其运行的物理或虚拟主机环境。 |
| Host_ip | string | 定义了主机的网络IP地址，为进程间的网络通信提供了必要的地址信息。 |
| Process_id | int32_t | 标识了与通信实体关联的进程ID，确保了进程级别的唯一识别。 |
| Channel_name | string | 记录了用于通信的通道名称，这个名称是通信双方约定的逻辑通道，用于区分不同的通信内容或策略。 |
| Channel_id | uint64_t | 基于通道名称的哈希值生成的通道ID，为每个通信通道提供了一个全局唯一的标识符。 |

![图 24](assets/cyberrt_analysis/image_024.png)

基于上述两个核心标识元素，进一步设计了 `Endpoint` 类。该类的设计目标在于整合 `Identity` `RoleAttributes`，建立一个统一的通信实体身份与属性描述框架。在 `Endpoint` 类的结构中，定义了两个关键成员变量： `id_` `attr_`。其中， `id_` 用于存储 `Identity`，以完整记录通信实体的唯一身份标识； `attr_` 用于存储 `RoleAttributes`，确保通信实体运行环境的相关信息得以全面保留。

`Transmitter` `Receiver` 作为核心通信实体，均继承自 `Endpoint` 类。这种继承设计使得 `Transmitter` `Receiver` 天然具备 `Endpoint` 类定义的身份标识与运行环境描述功能，从而能够在通信过程中高效支持身份识别、环境适配以及通信管理。

`Transport` 类被设计为全局单例类。这一设计特性确保了在系统整个生命周期内， `Transport` 类仅维持单一实例。Transport类对外提供了两个核心接口： `CreateTransmitter` `CreateReceiver`，这两者构成了通信中间件系统中创建发布方和订阅方的关键功能实现。 `CreateTransmitter` 接口用于生成发布方（`Transmitter`）实例，其接收两个必要参数：一是 `RoleAttributes` 类型的参数，用于精确标识通信实体的身份及环境属性；二是 `OptionMode` 类型的参数，用于指定通信模式。根据 `OptionMode` 的取值，接口将创建相应的 `Transmitter` 实例。具体而言，当 `OptionMode` 取值为 `RTPS` 时，将实例化一个 `RTPSTransmitter` 对象；当 `OptionMode` 取值为SHM时，则生成一个 `ShmTransmitter` 对象。 `CreateReceiver` 接口则负责创建订阅方（Receiver）实例，其参数设计与 `CreateTransmitter` 接口类似，同样包含 `RoleAttributes和OptionMode`。此外，该接口还需额外传入一个回调函数，该函数在 `Receiver` 接收到数据时被触发，以执行后续的数据处理任务。在C++11编程环境中，通过 `std::function` 对回调函数进行封装，从而实现灵活且类型安全的回调机制。

![图 25](assets/cyberrt_analysis/image_025.png)

### 3.5 发送/接收模块设计

#### 3.5.1 Transmitter

在上述通信架构中， `Transmitter` 类继承自Endpoint类，作为发送端的核心组件，其设计主要聚焦于数据发送、序列化、帧序号管理以及通信模式的选择。

![图 26](assets/cyberrt_analysis/image_026.png)

具体包括以下几个方面：

（1）抽象化接口：为确保 `Transmitter` 能够灵活支持多种通信模式，本文将 `Transmitter` 定义为一个抽象模板基类，所有具体通信实现（如基于共享内存的 `ShmTransmitter` 或基于 `FastRTPS的RTPSTransmitter`）均继承自该基类。模板参数指定为用户欲传输的数据结构类型，从而实现通用性与灵活性的结合。

| 方法名称 | 核心职责 |
| --- | --- |
| Enable() | 激活传输通道 |
| Disable() | 关闭传输通道，释放资源 |
| Transmit() | 执行协议相关的消息序列化与发送,子类必须实现传输策略 |

（2）帧序号管理：在 `Transmitter` 内部定义了一个无符号整型变量 `seq_num_`，用于为每条消息分配唯一的帧序号。这一设计旨在确保消息传输的顺序性，有效防止数据丢失或乱序现象的发生。

（3）支持消息附加信息：本文设计了 `msg_info_` 数据结构，用于存储消息的附加信息。该结构包含三部分关键字段，并提供了对应的获取与设置接口。每条实际发送的消息均附带一条 `msg_info_` 实例。 `Transmitter` 的构造函数负责对 `msg_info_` 进行初始化。

| 名称 | 类型 | 描述 |
| --- | --- | --- |
| seq_num | uint64_t | 发送数据的帧号 |
| sender_id | Identify | 当前Transmitter的id |
| channel_id | uint64_t | 发送的channel |

#### 3.5.2 Receiver

`Receiver` 类作为接收端的核心组件，同样继承 `Endpoint` 类，负责处理从 `Transmitter` 接收到的消息并进行相应响应。

| 参数名称 | 描述 |
| --- | --- |
| MessagePtr | 指向接收到的消息对象的智能指针 |
| MessageInfo | 接收到的消息相关的附加信息 |
| Roleattributes | 前接收端角色的属性 |

Receiver的构造函数需接收两个参数：一是RoleAttributes，用于初始化继承自Endpoint类的属性；二是MessageListener，用于初始化Receiver内部维护的回调函数对象msg_listener_。Receiver类定义了三个核心接口

| 方法名称 | 核心职责 |
| --- | --- |
| Enable() | 激活接收通道，初始化资源 |
| Disable() | 关闭接收通道，释放资源 |
| OnNewMessage(const MessagePtr&， const MessageInfo&) | 数据回调处理，调用 MessageListener 进行处理 |

其中，Enable()和Disable()的实现与Transmitter中类似，需由具体子类根据通信模式重写以确保适配性。OnNewMessage()为Receiver中的数据回调处理方法，每当接收到新消息时，该方法将被触发。它将消息对象（MessagePtr）、消息附加信息（MessageInfo）以及接收端的角色属性（RoleAttributes）传递至msg_listener_，并执行相应的调用操作。

![图 27](assets/cyberrt_analysis/image_027.png)

### 3.6 数据分发器设计

Dispatcher组件的核心功能在于接收Transmitter发送至共享主题的数据，并将其精确分发至对应的Receiver，从而触发相应的回调处理逻辑。为实现这一目标，Dispatcher需具备以下三项关键能力：

- （1）Receiver注册管理：Dispatcher负责管理所有Receiver实例，确保每个Receiver能够正确接收并处理其所订阅的消息。

- （2）消息获取与转发：Dispatcher需从不同共享主题中获取数据，并根据消息内容将其转发至适当的Receiver。

- （3）回调函数触发：在成功获取并转发数据后，Dispatcher需触发与接收数据关联的回调函数，以确保消息得到有效处理。

基于上述需求，在设计Dispatcher时引入了信号-槽机制。该机制是一种广泛应用于事件驱动系统的设计模式，能够有效解耦组件间的依赖关系，同时保障消息传递与处理的顺畅性。其核心概念包括：

- 信号（Signal）：表示事件或数据的发送，通常由发送方（如Transmitter）触发。当数据准备就绪或事件发生时，信号被激活。

- 槽（Slot）：表示对信号的响应或处理逻辑，通常由接收方（如Receiver）定义，描述消息或事件的处理方式。

![图 28](assets/cyberrt_analysis/image_028.png)

Slot类内部维护了一个支持可变模板参数包的可调用对象（Callback），并通过布尔变量标记当前槽的激活状态。由于一个信号可被多个槽观察，Signal类内部维护了一个双向链表（SlotList）以存储相关槽

![图 29](assets/cyberrt_analysis/image_029.png)

每个订阅该信号的槽通过Signal类的Connect函数添加至链表。该函数根据传入的Callback创建并激活新槽，将其插入SlotList，并返回一个表示信号与槽连接关系的Connection对象。Connection类内部包含两个关键变量：槽实例及其所观察的信号。当信号触发时，Signal类通过重载的()操作符遍历SlotList，依次执行各槽中的回调函数，从而实现信号至槽的高效传递。这种设计确保了信号与槽之间的松耦合，同时为异步事件处理提供了灵活且高效的机制。

通信模型中，一个channel的数据可被多个Receiver订阅。因此，可将一个channel绑定至一个信号，订阅该channel的Receiver则作为槽，通过信号-槽连接将其回调函数注册至信号。当channel接收到数据时，绑定的信号被触发，通知所有关联槽执行相应Receiver的回调函数。为此，设计了ListenerHandler类以管理channel与Signal的绑定关系。此外，信号与槽连接后生成多个Connection实例，ListenerHandler还负责管理这些连接，

![图 30](assets/cyberrt_analysis/image_030.png)

ListenerHandler维护了一个信号对象MessageSignal以及一个存储多个Connection的映射结构ConnectionMap。每个channel绑定一个独立的MessageSignal，用于管理该channel上所有Receiver的回调函数，而ConnectionMap以Receiver的Identity作为索引存储所有连接信息。当Receiver订阅channel时，ListenerHandler通过Connect方法将Receiver的回调函数注册至MessageSignal，并返回Connection记录该绑定关系；当channel数据到达时，MessageSignal调用Run函数依次触发所有订阅者的回调函数。

前文已详细阐述了Dispatcher组件的设计逻辑与信号-槽机制的基本架构。以下将进一步探讨Dispatcher的具体实现过程，。Dispatcher被设计为虚基类，旨在提供通用的消息分发机制。然而，由于底层通信方式的差异，数据获取方法需由Dispatcher子类根据具体需求实现。因此，Dispatcher为不同通信协议预留了定制化的数据获取接口。

![图 31](assets/cyberrt_analysis/image_031.png)

为实现 `channel` 与信号的绑定， `Dispatcher` 内部设计了一个名为 `msg_listeners_` 的映射结构，用于保存 `channel` `MessageSignal` 的对应关系。每个 `channel` 对应一个 `ListenerHandler` 实例，而每个 `ListenerHandler` 内部维护其 `ConnectionMap`，通过两级索引机制建立 `Receiver` `channel` 的订阅关系。 `Dispatcher` `AddListener` 函数负责建立此二级连接：首先根据传入的 `channel_id` `msg_listeners_` 中进行索引，若无对应 `ListenerHandler` 则创建新实例并建立与 `channel_id` 的映射关系；若存在则直接获取对应实例。随后，调用 `ListenerHandler` `Connect` 方法注册传入的回调函数。

![图 32](assets/cyberrt_analysis/image_032.png)

通过上述两级索引机制，可精确定义Receiver与channel的对应关系。前文提及，基于底层通信方式的差异，Dispatcher派生出两个子类。这些子类额外实现获取channel数据的具体方法，并在数据到达时依据两级索引依次执行所有关联回调函数。

## 4.基于FastRTPS的通信实现

### 4.1 FastRTPS通信流程

![图 33](assets/cyberrt_analysis/image_033.png)

在基于FastRTPS实现跨进程通信时，发送端和接收端需遵循特定流程完成配置，以实现数据通信。其具体步骤如下所述，在发送端，首先要创建RtpsParticipant。接着，创建RtpsWriter的配置信息实例并完成填充，随后创建RtpsWriter和RtpsWriter History，最后将RtpsWriter进行注册。准备工作完成后，就可以进行数据装载与发送。在接收端，同样需要先创建RtpsParticipant，然后创建RtpsReader的配置信息实例并填充相关信息，创建RtpsReader并为其设置回调函数，再创建RtpsReader History，完成这些步骤后，就能在接收到数据时执行回调操作。当发送端和接收端都按照上述流程配置完成，双方即可开始通信。

![图 34](assets/cyberrt_analysis/image_034.png)

### 4.2 基于FastRTPS的发送端的实现

![图 35](assets/cyberrt_analysis/image_035.png)

在本通信架构中，RtpsTransmitter负责实现基于FastRTPS的发送端功能，具体设计思路如下：在FastRTPS通信模型中，一个RtpsParticipant可创建多个RtpsWriter。因此无需为每个RtpsTransmitter单独创建RtpsParticipant，同一进程内的所有RtpsTransmitter可共享由Transport单例类创建的全局RtpsParticipant。在具体实现时，本文基于RtpsParticipant的向上继续抽象了一层Participant。

RtpsTransmitter重载的Enable函数按照创建RtpsWriter的流程执行初始化操作，完成后生成RtpsWriter及WriterHistory实例。Enable操作完成后，RtpsTransmitter即可通过Transmit函数发布数据。Transmit函数发送的数据包含两部分：Message（用户定义且支持序列化的数据结构）和MessageInfo（附加消息）。这两部分数据最终被写入WriterHistory。在FastRTPS中，WriterHistory缓存的数据结构由附加消息（WriteParams）和缓存消息（CacheChange_t）组成，其中MessageInfo被转换为WriteParams，Message被转换为CacheChange_t。随后，这两部分数据通过RtpsWriter发送至网络。

### 4.3 基于FastRTPS的接收端的实现

![图 36](assets/cyberrt_analysis/image_036.png)

基于FastRTPS的接收端设计时引入了RtpsReader的抽象层Reader，其内部包含RtpsReader、ReaderHistory和ReaListener三个组件。ReaListener是RtpsReader的回调处理类：当RtpsReader从ReaderHistory读取数据后，ReaListener的onNewCacheChangeAdded函数被自动触发。该函数调用ReaListener内部维护的回调函数（callback）完成处理。通过Reader抽象层，统一了基于FastRTPS接收端的组件设计。

### 4.4 基于FastRTPS的数据订阅端的实现

数据订阅端由RtpsReceiver和RtpsDispatcher共同构成，二者需与Reader建立关联，具体实现如下：RtpsReceiver的回调函数首先在OnNewMessage函数中进行初步封装，随后通过Enable函数完成注册。注册过程调用RtpsDispatcher的AddListener函数实现，该函数以当前Receiver的channel_id为索引，将RtpsReceiver的OnNewMessage函数注册至前文所述的二级回调索引表。注册完成后，调用AddReader函数创建新的Reader实例，并在创建时将RtpsDispatcher的OnMessage函数指定为Reader的回调函数。由此，当channel上的Reader接收到数据时，onNewCacheChangeAdded函数被触发，继而调用RtpsDispatcher的OnMessage函数。OnMessage函数根据channel_id，在二级回调索引表中依次执行订阅该channel的所有Receiver的OnNewMessage函数，从而实现数据的分发与回调执行。

## 5.基于共享内存的通信实现

### 5.1 什么是共享内存

共享内存（Shared Memory）是操作系统层面实现高效进程间通信（Inter-Process Communication, IPC）的关键机制，其核心设计理念在于突破传统进程间内存隔离的限制，使多个进程能够直接访问同一物理内存区域，从而显著提升数据传输效率并减少通信过程中的数据复制开销。

![图 37](assets/cyberrt_analysis/image_037.png)

### 5.2 CyberRT共享内存通信模型

![图 38](assets/cyberrt_analysis/image_038.png)

发送进程中的Transmitter在发送数据时会绑定一个确定的 `channel_id`，同时根据此 `channel_id` 去创建一片共享内存，这片共享内存被定义成一个 `Segment`。接收进程中的 `Receiver` 也会存在自己所关注的 `channel_id`，在接收进程设计了一个 `SegmentMap：<channel_id, Segment>` 的数据结构， `SegmentMap` 保存了 `channel_id` 和对应共享内存 `Segment` 之间的索引关系， `Receiver` 在获取对应 `channel_id` 上的数据时会首先向 `SegmentMap` 中注册，后续获取数据通过去 `SegmentMap` 根据 `channel_id` 找到 `Segment` 从而拿到数据。 `Transmitter` 在向一个 `Segment` 写入数据后会发送通知信息代表自己已经将数据写入完毕， `Receiver` 可以从此 `Segment` 中拿到数据。通知信息被定义为 `ReadableInfo`，在同一主机中会专门创建一块名为 `Indicator` 的共享内存用于存放这些通知信息。在接收进程中 `Dispatcher` 用于监测是否有 `Segment` 上的数据被更新写入了， `Dispatcher` 内部会有一个单独的线程不断的去遍历读取 `Indicator` 上的通知消息来判断是哪个 `channel_id` 上的 `Transmitter` 发送了数据，即如果发送进程的 `Transmitter` 向其 `channel_id` 对应的 `Segment` 写入数据了则 `Dispatcher` 会实时监测到将数据分发给订阅者。

#### 5.2.1 Segment定义

Segment的内存结构定义如图所示，每个Segment共享的内容有：一个State、n个Block、n个Buffer、一个Unused。State控制的是当前Segment进程间的共享状态；Buffer储存了Transmitter发送的每条数据；Block控制了Buffer的读写状态；Unused为未使用内存区域，设置为冗余内存。

一个Segment的内存占用大小是和想要传递的消息数据大小息息相关的。具体地，比如假设传递的一条消息的大小在10kb~100kb，则对应第2条规则，首先规则中定义了每个Block的大小为1024字节，一个Segment中Block个数为128，buffer的个数也对应为128个，一个buffer由两部分组成：承载消息的Message和额外的MessageInfo。MessageInfo的大小固定为1024个字节，因此此时一个buffer的大小就是128kb+1kb =129kb。除此之外规定Segment头部的State的大小为1024字节，Segment的尾部未使用的部分占用的大小为1024*4=4kb。

| 消息大小 | Block数量 | Buffer数量 | 消息占用内存（字节） |
| --- | --- | --- | --- |
| 0~16k | 512 | 512 | 1024*16 |
| 16k~128k | 128 | 128 | 1024*128 |
| 128k~1M | 64 | 64 | 1024*1024 |
| 1M~8M | 32 | 32 | 1024*1024*8 |
| 8M~16M | 16 | 16 | 1024*1024*16 |
| 16M~32M | 8 | 8 | 1024*1024*32 |

State由四个原子变量组成，need_remap_用于控制当前的Segment是否需要重新映射，ceiling_msg_size_代表消息数据的大小即一个Buffer的字节数，从上面的规则可以看出，如果数据消息越大，那么Segment维护的队列长度越短。seq_代表的是当前正在写的Block的索引，Transmitter每发送一条消息就会去写入一个Block和一个Buffer，每次写完数据后就会将seq+1，reference_count代表使用这片内存的用户的个数。

![图 39](assets/cyberrt_analysis/image_039.png)

Block由三个原子变量组成，，lock_num_用于控制Block对应的那个buffer的读写互斥，用于做到进程间的安全读写，msg_size__和msg_info_size_代表着消息的长度。

![图 40](assets/cyberrt_analysis/image_040.png)

#### 5.2.2 Indicator定义

为了实现多进程间各发布者和订阅者之间的消息通知机制，创建了一个特殊的数据结构Indicator，当第一个发布节点启动后则会去开辟一块全局唯一的共享内存用于存放Indicator。此Indicator是同主机上所有发布者和订阅者共享的

![图 41](assets/cyberrt_analysis/image_041.png)

Indicator为一个队列形的数据结构，可存储4096个ReadableInfo，每个ReadableInfo会对应一个索引，此索引会被写入到Indicator尾部的seq数组中，因此seq数组的大小也为4096。头部的next_seq是一个原子变量代表着下一个可写的ReadableInfo的索引，host_id为每个主机的唯一标识；channel_id 即代表发布者向哪个channel_id上的Segment写入数据；block_index即代表着写入数据的Segment的block索引。

![图 42](assets/cyberrt_analysis/image_042.png)

### 5.3 基于共享内存的发布方实现

通信架构中ShmTransmitter会实现基于共享内存的发布方，其软件架构如图所示。根据通信流程可知，ShmTransmitter会向一个channel上写数据，并且写入的数据结构类型也是发送方事先确定好的，每个channel会对应一个Segment，因此ShmTransmitter在发布数据时会先去根据要发布的数据结构的类型和大小根据上述的规则去创建一片Segment，即在重载的Enable函数中会根据当前Transmitter的channel_id去新建一块Segment，Segment为一片全局的共享内存，在linux环境下有两种方式来创建共享内存，分别是基于System V IPC和 POSIX IPC，使用这两种方式都可以。

![图 43](assets/cyberrt_analysis/image_043.png)

在创建完毕Segment后就可以往这片Segment上写入数据了，通过Transmitt函数来实现。数据写入的目标是向Segment中的其中一个Block和对应的Buffer填入数据，因此需要事先拿到一个Buffer的索引，而State的seq_就记录了该索引。State中的seq_初始值为0，每一次获取可写的Block索引时都会将seq_的值增加1，如果seq_的值超过了当前Segment的Block的数量，则从头轮转，即使用取余操作，使得seq_的值限定在0和Block的数量数量之间。同时获取可写的Block索引这步操作是一个循环操作，只有在确定拿到的这个Block的索引对应的Block是可写的才会将此索引返回从而跳出循环操作。Block是根据头部的lock_num_来进行读写互斥的，lock_num_是一个原子变量，初始值为0，因此对此变量的读写是进程安全的，假设当前的Block是可写的，那么会去原子性的判断ock_num_的值是否为0，如果为0，则将lock_num_的值置为负数，代表有一个进程已经占用了此Block，如果此时有另外一个进程也想来对此Block进行写入，则先判断lock_num_的值发现为负数，则不可被此进程进行写。

通过上面的操作就能从Segment中去拿到一个可写的Block和对应的Buffer，接着就是向此Block和Buffer写入数据，当写入数据后需要释放对此Block和Buffer的独占所有权，这里就是将此Block的lock_num_的值重新置为0，说明没有进程在对此Block写入数据了。

当ShmTransmitter向一个channel_id上的Segment中的某个Block和Buffer上写入完毕数据后，接着需要填充一个ReadableInfo，因此首先需要向Indicator中请求，此时全局的Indicator头部的next_seq就是可写的ReadableInfo的索引，发布者写入ReadableInfo之前会将next_seq原子性的增加1，然后再向拿到的索引处写入通知信息。

订阅者进程中会不断读取Indicator上的ReadableInfo的信息进行数据分发，具体来说内部会单独启用一个线程，此线程的主体为一个无限循环的函数，内部会单独保存一个本地的seq索引，初始值为0。线程循环函数会循环读取Indicator头部的next_seq的值和本地的seq进行比对，如果next_seq的值不等于本地的seq则说明由其他发布者发布了数据并且写入了ReadableInfo，此时就可根据本地保存的seq去Indicator索引seq数组，然后将本地的seq更新为seq数组中的值，接着就可去拿到本地seq对应的ReadableInfo，最后比对channel_id判断当前发布者进程是否包含此channel_id的订阅者，如果存在则根据channel_id去索引Segment，然后根据ReadableInfo中的block_index去把发布者写入的数据读取出来。

### 5.4 基于共享内存的订阅方实现

![图 44](assets/cyberrt_analysis/image_044.png)

基于共享内存的数据订阅方由ShmReceiver与ShmDispatcher联合实现，具体设计如图所示，ShmReceiver的实现和RtpsReceiver类似，会把传入ShmReceiver的回调函数进行打包后然后调用ShmDispatcher的AddListener函数。在ShmDispatcher中定义了SegmentMap：<channel_id, Segment>，用于保存channel_id和Segment的索引关系，在AddListener函数中会根据ShmReceiver的channel_id去创建一块Segment，创建完毕后就会将索引关系注册到SegmentMap中。在ShmDispatcher中单独创建了一个独立的线程thread_,此线程的执行主体为ThreadFunc函数，在ThreadFunc函数内部会不断地轮询Indicator去获取ReadableInfo，如果有ShmTransmitter发送了数据则就会往Indicator中写入一条新的ReadableInfo，此时会被ThreadFunc捕捉到，如果此ReadableInfo的channel_id能在SegmentMap中查找到则说明是当前进程的ShmReceiver订阅的。随后将读取到的ReadableInfo传递给ReadMessage函数处理，在ReadMessage函数中会取出对应的Segment，再从此Segment中取出Block和Buffer，最后将Buffer中的Message和MessageInfo传递给OnMessage函数，最后通过信号槽机制执行回调处理。

在通信中间件框架中，拓扑机制是实现网络节点互联管理的核心组成部分，其设计目标在于确保分布式系统中节点加入或退出时，网络能够动态调整并维持通信的连贯性与一致性。拓扑结构本质上是网络中各站点互联形式的抽象表达，在本文设计的通信中间件中体现为：当一个新节点加入通信平面时，其他节点通过广播机制感知其存在并更新全局拓扑图。新节点可能扮演发布者或订阅者的角色，在正式参与数据交互前，需广播其属性信息，以便网络中的其他节点据此建立连接。然而，如何高效地表示和管理这种动态的节点关系，是拓扑机制设计的关键问题。

在分布式系统中，节点间的通信关系具有方向性（例如从发布者到订阅者的数据流）和动态性（节点可能随时加入或退出），这对拓扑表示方法提出了较高要求。有向图作为一种经典的图论模型，能够以O(V+E)（E为边数）的空间复杂度高效表示稀疏网络，同时通过邻接表或边列表结构支持节点的动态增删操作。此外，有向图天然支持方向性关系的表达，能够清晰刻画发布者到订阅者的单向数据流，符合发布-订阅架构的通信特性。因此，本文选择基于有向图构建拓扑机制，以充分利用其在表示复杂网络关系、支持动态调整及优化查询效率方面的优势。

在具体实现中，本设计通过有向图抽象分布式系统中节点间的通信关系，其中顶点表示通信实体，有向边表示数据流方向（如从发布者到订阅者的Channel连接）。当新节点加入时，其属性信息通过广播分发，其他节点据此更新本地拓扑图，从而实现网络的自适应调整。以下将从角色定义、底层数据结构及动态管理三个方面，详细阐述该机制的设计与实现。

## 6.基于有向图的拓扑机制设计

### 6.1 拓扑图中的角色定义

在发布-订阅架构的基础上，进一步抽象出拓扑图中的角色，以清晰描述节点间的通信关系。如图所示，拓扑图中的核心角色包括Publisher（发布者）、Subscriber（订阅者）和Node（节点）。这些角色的定义如下：

Publisher（发布者）：负责生成并发布数据的实体，对应于前文所述的Transmitter。一个Publisher通过指定的Channel发布数据，其身份由Identity和RoleAttributes唯一标识。

Subscriber（订阅者）：负责订阅并接收数据的实体，对应于Receiver。一个Subscriber通过订阅特定的Channel获取数据，并通过回调函数处理接收到的信息。

Node（节点）：通信平面中的基本管理单元，一个Node可以同时包含多个Publisher和Subscriber。在一个进程中，可创建多个Node，Node通过Transport层提供的接口创建和管理这些角色，并维护其与外部节点的连接关系。

![图 45](assets/cyberrt_analysis/image_045.png)

### 6.2 拓扑图的底层数据结构设计

前文已阐明，有向图因其在表示方向性关系和支持动态调整方面的优势，被选为拓扑机制的核心模型。本节聚焦于拓扑图的组成要素——顶点（Vertice）、边（Edge）和图（Graph），以下从顶点与边的定义、图的整体结构及其关系表达三个方面，系统阐述该数据结构的设计。

- 顶点是拓扑图的基本构成单元，代表分布式通信平面中的独立实体。每个顶点对应于一个Node节点。

- 边是有向图中连接顶点的纽带。每条边由三个要素组成，如表所示：

| 参数名称 | 描述 |
| --- | --- |
| 源顶点（src） | 数据流的起点，对应发送方的Node节点。 |
| 目标顶点（dst） | 数据流的终点，对应接收方的Node节点。 |
| 边属性（value） | 描述边的信息，对应通信中的Channel标识 |

图（Graph）作为顶点与边的集合，提供了拓扑关系的全局视图。图采用邻接表形式组织，其结构由以下两个主要部分构成：

- 邻接表（Adjacency List）：邻接表以每个顶点为中心，记录其所有下游顶点（即出边指向的目标顶点）。邻接表通过键值映射实现，其中键为源顶点的标识，值为目标顶点的集合。

- 边信息集合（Edge Info）：为支持双向关系查询，图中额外维护了一个边信息集合，以边属性（如Channel标识）为索引，记录与该属性相关的所有源顶点和目标顶点。

通信平面中的拓扑关系可通过图（Graph）进行描述，如图所示，通信平面中存在了四个节点：NodeA、NodeB、NodeC、NodeD，这四个节点对应图中的顶点，每个节点中分布着Publisher和Subscriber，节点与节点间通过channel互相传递数据，自然的channel标识就被设置为拓扑图的边。

![图 46](assets/cyberrt_analysis/image_046.png)

### 6.3 拓扑图的动态管理

拓扑的动态管理通过节点管理器来实现（NodeManager），每个节点都会对应一个节点管理器，NodeManager会在本地维护一张拓扑图，当有新的通信角色加入或者离开拓扑图时都会广播变更消息（ChangeMsg），已在图中的节点就会根据此广播的变更消息更新本地维护的拓扑图。ChangeMsg消息结构定义如表所示。

NodeManager的数据广播操作借助FastRTPS实现。在NodeManager中，分别维护一个RtpsWriter和RtpsReader，用于发送和接收ChangeMsg。如图所示，当Publisher或Subscriber加入或退出时，其所属NodeManager通过RtpsWriter向"change_broadcast"通道发送ChangeMsg，所有节点的RtpsReader从该通道接收消息，并根据接收到的ChangeMsg更新本地拓扑图。例如，一个新Publisher加入Node A时，NodeManager广播包含其RoleAttributes的ChangeMsg，其他节点的NodeManager据此在本地图中添加相应的边。

| 名称 | 描述 |
| --- | --- |
| Timestamp | 时间戳 |
| OperateType | 角色动作，代表加入还是离开拓扑图 |
| RoleType | 角色类型，拓扑图中有三种类型：Node、Pubslisher、Subsriber |
| RoleAttributes | 角色的通信标识，其中包含了Channel相关信息 |
| NodeName | 角色所属的Node的标识 |

![图 47](assets/cyberrt_analysis/image_047.png)

### 6.4 拓扑机制设计

![图 48](assets/cyberrt_analysis/image_048.png)

![图 49](assets/cyberrt_analysis/image_049.png)

## 7.协程调度框架

### 7.1 什么是协程

协程的核心在于将程序的执行流程划分为多个可控的片段，每个片段能够在特定时点暂停或恢复运行。这种机制通过协作式调度实现，开发者可在代码中显式指定挂起和恢复的时机，从而避免传统线程因抢占式调度带来的复杂同步问题。协程的生命周期包括以下四个阶段：

1.创建（Creation）：协程通过特定的语法或函数被创建，此时协程处于就绪状态，等待被调度执行。

2.挂起（Yield）：协程在执行过程中可以主动或被动地暂停执行，将控制权交还给协程调度器。挂起操作通常在等待 I/O 操作、等待其他协程完成或主动让出 CPU 时发生。

3.恢复（Resume）：协程调度器可以在适当的时候恢复协程的执行，从上次挂起的位置继续运行，直到完成任务或再次挂起。

4.销毁（Destruction）：当协程完成任务后，会被销毁并释放占用的资源。

![图 50](assets/cyberrt_analysis/image_050.png)

- 如上图左边假设一个 `MainTask` 是一个线程去调用 `Task()` 函数去执行一个功能，如果 `Task()` 是一个普通函数，那么 `MainTask` 会等待 `Task()` 执行完毕返回后继续执行 `MainTask` 的步骤

- 如上图右边如果 `MainTask` 去执行 `Cotask()`，而 `Cotask()` 是一个协程， `Cotask()` 在执行的过程中可以通过 `yield()` 或者 `await()` 这样的函数暂停自己的执行，并且返回到 `MainTask` 继续执行，而主函数也可以调用 `resume()` 这样的函数重新回到 `Cotask()` 这个协程执行，并不会像函数那样必须执行完毕才返回。这样就做到了用户态的并发，一个线程里可以存在多个协程，并且可以提供一个协程调度器来调度这些协程进行执行。

- 协程实现的关键在于如何在协程切换的时候能够保存当前的执行信息，并且在切换回当前协程时能够恢复执行状态继续往下执行

- 相比于线程，线程是操作系统调度的最小单位，每个线程都会占用cpu时间片，同时需要切换线程上下文，协程在用户态切换，带来的开销会小很多，当然协程只是并发并不是并行。

![图 51](assets/cyberrt_analysis/image_051.png)

### 7.2 协程框架的设计

#### 7.2.1 协程栈管理

实现的协程为有栈协程（Stackful Coroutine），即每个协程拥有独立的栈空间。与无栈协程（Stackless Coroutine）相比，有栈协程能够更灵活地支持复杂的函数调用和上下文保存，尽管其内存开销稍大。为单个协程执行分配的栈空间大小为2MB，这一容量足以容纳协程运行所需的上下文信息，包括函数调用栈、局部变量和寄存器状态。协程上下文的具体内容因CPU架构而异，针对当前主流嵌入式和服务器平台，实现了AArch64和x86_64两种CPU架构下的协程设计。以x86_64架构为例，具体讲解协程框架的设计与实现细节。

| Register | Usage | Callee saved |
| --- | --- | --- |
| rax | 临时寄存器；在可变参数情况下，传递有关使用的向量寄存器数量的信息；第一个返回寄存器 | No |
| rbx | 被调用方保存的寄存器 | Yes |
| rcx | 用于向函数传递第四个整数参数 | No |
| rsp | 栈指针 | Yes |
| rbp | 被调用方保存的寄存器，可选择用作栈帧指针 | Yes |
| rsi | 用于向函数传递第二个参数 | No |
| rdi | 用于向函数传递第一个参数 | No |
| r8 | 用于向函数传递第五个参数 | No |
| r9 | 用于向函数传递第六个参数 | No |
| r10 | 临时寄存器，用于传递函数的静态链指针 | No |
| r11 | 临时寄存器 | No |
| r12~r14 | 被调用方保存的寄存器 | Yes |
| r15 | 被调用方保存的寄存器，可选择用作全局偏移表基指针 | Yes |
| r16~r31 | 临时寄存器 | No |

根据x86_64的应用程序二进制接口（ABI）规定，如表所示，在进行函数调用时，被调用者（Callee）需要保存rbx、rbp、rsp、r12、r15总共7个寄存器。这些寄存器在函数调用链中起到关键作用，例如rbx和r12、r15用于保存长期使用的变量，rbp作为栈帧指针，而rsp则维护栈顶位置。协程的本质是一个特殊的函数，其切换过程本质上是对函数执行流的控制，因此在进行协程切换时，也需要将这7个寄存器保存到协程栈中，以确保切换后协程能够正确恢复执行状态。在CyberRT的设计中，rsp寄存器由于其特殊性（直接影响栈操作），被保存在额外的独立空间中，而rdi寄存器则因需要传递参数（例如协程初始化时的入口函数指针）而被一并保存至栈中。每个寄存器占用8字节（64位架构下），因此协程栈中需要56字节的空间来存储这些寄存器相关信息。此外，考虑到实际应用中可能涉及更深的调用栈和额外的局部变量，2MB的栈空间设计既保证了足够的余量，又避免了过度的内存浪费。

![图 52](assets/cyberrt_analysis/image_052.png)

基于上述对协程栈的需求，设计了RoutineContext结构来代表协程栈空间，并额外设置了一个sp变量用于指向协程栈的栈底位置。这一设计便于在切换时快速定位栈底并恢复上下文。RoutineContext会在创建协程之前进行初始化，其初始化过程如图所示。在初始化RoutineContext时，首先将rdi寄存器指向一个名为CRoutine的模块，此CRoutine是与当前RoutineContext绑定的具体协程实现，负责定义协程的执行逻辑。其余寄存器的值（如rbx、r12~r15等）在初始化时被置为0，以避免未定义行为。CRoutineEntry作为一个函数指针，会被设置为指向一个具体的执行函数（通常是协程的入口函数），而RoutineContext的sp变量则被设置为当前栈空间的栈底地址，即存放rbp寄存器值的内存地址。这一栈底地址的选择考虑了x86_64架构下栈的向下增长特性，确保后续压栈操作不会覆盖关键数据。

#### 7.2.2 协程主体

协程的主体由CRoutine模块构成，其设计目标是为协程提供一个清晰的逻辑封装，包括状态管理、上下文绑定和执行控制。CRoutine的类成员变量如表所示，类成员函数如表所示。

CRoutine类成员变量

| 名称 | 用途 |
| --- | --- |
| Name | 协程的名字 |
| State | 协程的状态 |
| Context | 协程绑定的RoutineContext |
| Priority | 协程的优先级 |
| Main_stack | 主栈指针 |
| Current_routine | 当前线程执行的协程对应的CRoutine对象 |
| Func | 协程的执行体函数 |

CRoutine对外接口函数

| 名称 | 用途 |
| --- | --- |
| Stop() | 设置协程的状态为STOP |
| Wake() | 设置协程的状态为READY |
| HangUp() | 设置协程的状态为IO_WAIT |
| Sleep() | 设置协程的状态为睡眠，暂停执行一段时间 |
| Yield() | 挂起当前协程 |
| Resume() | 恢复执行当前协程 |
| GetMainStack() | 获取主栈地址 |
| GetCurrentRoutine() | 获取Current_routine的值 |

CRoutine支持五种状态的相互切换，包括READY（就绪）、RUNNING（运行）、IO_WAIT（I/O等待）、SLEEP（睡眠）和STOP（停止），其状态转换过程如图所示。

![图 53](assets/cyberrt_analysis/image_053.png)

在初始化时，CRoutine被设置为READY状态，表示协程已准备好被调度器分配资源执行。状态的切换通过定义的成员函数实现，Sleep()可用于暂停协程以等待定时事件，而HangUp()则适用于异步I/O操作([52])的等待场景。在构造CRoutine时，会同步创建一个对应的RoutineContext，并通过Context成员变量建立关联。RoutineContext中的CRoutineEntry函数负责调用当前CRoutine的Run()函数以执行协程逻辑，执行完毕后则调用Yield()函数挂起当前协程，从而将控制权交回调度器。

#### 7.2.3 协程执行

协程的执行由主线程中的协程调度器负责分配。在一个主线程中，可能同时存在多个协程，每个协程都可以被调度器动态切换执行。协程在运行时占用主线程的CPU时间片资源，与传统的多线程并发不同，协程通过协作式调度避免了线程间的竞争开销。调度器通过调用协程的Resume()函数恢复协程的执行，该函数内部实现换栈操作，即先保存主线程的栈状态，再恢复目标协程的栈状态。执行Resume()函数前，主线程栈和协程栈的状态如图1所示；执行后，栈状态如图2所示。

1. 协程执行前栈空间

![图 54](assets/cyberrt_analysis/image_054.png)

协程执行后栈空间

![图 55](assets/cyberrt_analysis/image_055.png)

Resume()函数总共做了五个步骤：

- Step1保存主线程上下文，执行push指令，将rdi、r12~r15、rbx、rbp保存到主线程的栈空间中。随着压栈操作的进行，主线程的栈指针也会发生相应变化。

- Step2保存主栈指针，将主栈的栈指针保存到即将切换的协程的Main_stack成员变量中。协程执行完毕后，将根据Main_stack的值恢复主线程的上下文。

- Step3切换协程栈，协程的栈指针保存在RoutineContext的sp变量中，通过将rsp寄存器的值设置为sp变量的值，即完成了协程栈的切换。

- Step4恢复协程上下文，执行pop指令，将保存在协程栈中的rdi、r12~r15、rbx、rbp恢复到CPU的寄存器中，从而完成换栈操作。

- Step5跳转执行，执行ret指令，ret会从栈顶弹出一个值，并将该值加载到指令指针（RIP寄存器）中。此时，RIP会指向CRoutineEntry，而CRoutineEntry内部会调用协程的Run()函数，从而实现协程的执行。

#### 7.2.4 协程挂起

上文提到，在CRoutineEntry函数中，协程完成Run()函数的执行后，需要调用Yield()函数主动将当前线程的CPU使用权交还给主线程继续执行。与线程的抢占式调度不同，协程的挂起是协作式的，由协程自身决定何时让出控制权。协程挂起的逻辑与运行逻辑相反：运行时是从主线程切换到协程，需要保存主线程上下文并恢复协程上下文；而挂起时则是保存当前协程的上下文并恢复主线程的上下文，其过程如图3所示。

3. 协程挂起栈空间

![图 56](assets/cyberrt_analysis/image_056.png)

Yield()函数同样涉及到五个步骤的操作：

- Step1保存协程上下文，执行push指令，将当前协程的上下文（即rdi、r12~r15、rbx、rbp）保存到协程栈中，此时会发生压栈操作。

- Step2保存协程栈地址，将当前的rsp指针所指向的协程栈地址保存到RoutineContext的sp变量中。

- Step3切换主栈，在Resume()函数中，主栈的栈指针已被保存到Main_stack变量中，因此将rsp的值设置为Main_stack的值，即完成了从协程栈到主栈的切换。

- Step4恢复主线程上下文，执行pop指令，将Resume()函数中保存在主栈中的rdi、r12~r15、rbx、rbp寄存器的值恢复到CPU寄存器中。

- Step5返回主线程，执行ret指令，恢复主线程的执行流程。

### 7.3 协程调度器的设计

基于协程的程序运行逻辑如图4所示，在一个进程（Process）内运行着多个线程（Thread），每个线程内部运行着多个协程（CRoutine）。这些协程通过主进程的协程调度器（Scheduler）进行管理和调度，每个协程绑定独立的RoutineContext以保存其栈和上下文信息。调度器的设计目标是实现协程的高效分配和执行，确保任务的实时性和资源利用率。

![图 57](assets/cyberrt_analysis/image_057.png)

代码涉及到几个重要的类:

- `sheduler`：调度器基类

- `processor`：抽象的cpu基类

- `processor_context`：抽象cpu的上下文

具体实现的子类：

- `SchedulerClassic` `SchedulerChoreography` `sheduler` 的子类，代表两种不同的调度器，目前只实现了 `SchedulerClassic` 这种调度器

- `ClassicContext` `ChoreographyContext` `processor_context` 的子类，代表两种调度器对应的抽象cpu的上下文

这些类的关系如图所示：

![图 58](assets/cyberrt_analysis/image_058.png)

#### 7.3.1 调度器配置

协程调度器支持通过配置文件灵活调整其运行特性，以适应不同的应用需求。一份典型的调度器配置文件采用JSON格式，便于解析和修改。其中，policy字段用于指定调度器的调度策略，本文目前实现了一种名为classic的调度策略；classic_conf字段则用于定义classic策略下的具体配置细节，例如线程分组和协程优先级。

![图 59](assets/cyberrt_analysis/image_059.png)

在classic策略下，调度器会对进程中的线程和协程进行分组管理，同一组内的线程和协程共享相同的调度方式和资源分配策略。组（groups）支持的配置选项如表所示，涵盖了线程数量、CPU亲和性、调度策略和任务优先级等关键参数。配置文件中的tasks字段用于定义当前组下运行的协程，用户可以通过该字段设置协程的名称和优先级。例如，在机器人系统中，可将环境感知任务配置为高优先级协程，而日志记录任务配置为低优先级协程，以确保关键任务的实时性。

| 配置选项 | 用途 |
| --- | --- |
| name | 组的名字 |
| processor_num | 线程数量 |
| affinity | 线程的cpu亲和性 |
| processor_policy | 线程调度策略 |
| processor_prio | 线程优先级 |
| tasks.name | 协程的名字 |
| tasks.prio | 协程的优先级 |

#### 7.3.2 调度器管理

- 调度器（Scheduler）的主要成员函数如表所示，涵盖了任务创建、派发和线程管理的核心功能。

| 成员函数 | 用途 |
| --- | --- |
| CreateTask() | 创建协程任务 |
| DispatchTask() | 派发协程任务到线程上 |
| CreateProcessor() | 创建线程，并设置cpu亲和性和调度策略 |
| NotifyProcessor() | 唤醒线程 |

在Scheduler的构造函数中，首先会解析配置文件并读取相关配置信息，然后调用CreateProcessor()函数。该函数会根据配置文件中的processor_num参数创建相应数量的线程，并依次设置线程的CPU亲和性策略和调度策略。

线程的CPU 亲和性策略可通过POSIX线程库中的 pthread_setaffinity_np函数实现，CPU 亲和性策略包括以下两种模式:

- “1to1”模式：每个线程在运行过程中始终绑定到一个固定的 CPU 核心。例如，在group2中，CPU亲和性策略设为“1to1”，线程数量为16个，核心号范围为“8-15,24-31”。在此模式下，1号线程仅能运行在8号CPU上，2号线程仅能运行在9号CPU上，依此类推。

- “range”模式：线程可以在指定的 CPU 核心范围内自由调度。例如，在 group1 中，设置的可运行CPU核心号为“0-7,16-23”，线程数量为16个。在此模式下，这16个线程可在CPU -7和16-23之间灵活运行。

线程的调度策略决定了线程在系统中的运行方式，影响其优先级和执行顺序。POSIX线程库提供pthread_setschedparam函数，用于设置线程的调度策略和优先级。常见的调度策略包括：

- 1.SCHED_FIFO([57])（先进先出调度）：该策略适用于实时任务，线程按照优先级执行，高优先级线程不会被低优先级线程抢占，直到线程主动释放CPU或被阻塞。

- 2.SCHED_RR([58])（时间片轮转调度）：该策略与 SCHED_FIFO 类似，但线程会在相同优先级下轮流执行，每个线程拥有固定的时间片，时间片到期后，调度器会将其放到同优先级的队列末尾。

- 3.SCHED_OTHER([59])（普通时间共享调度）：这是默认的调度策略，适用于大多数普通任务。线程的优先级较低，并且调度器会根据系统负载动态调整线程的执行顺序，以保证公平性。

Scheduler创建的所有线程会共同访问一个全局的数据结构：CR_GROUP，CR_GROUP是一个映射表，以配置文件中的group的name作为键，MULTI_PRIO_QUEUE作为值，MULTI_PRIO_QUEUE为一个数组，此数组按照协程的优先级进行排列，数组中的每一个元素即为此优先级对应的协程队列。

![图 60](assets/cyberrt_analysis/image_060.png)

在完成线程的创建后，全局的线程布置结构如图所示，每个线程主体为Run()函数，此函数的逻辑为：（1）根据当前线程所属的group的名字作为键去访问CR_GROUP中对应的协程优先级数组。（2）通过双重循环遍历，检查所有队列中是否有状态为READY的协程。若找到，则返回该协程并调用Resume()执行；若无就绪协程，则阻塞线程等待NotifyProcessor()唤醒。

![图 61](assets/cyberrt_analysis/image_061.png)

协程任务的创建是通过CreateTask()函数来实现的，在此函数中会创建一个新的协程（CRoutine），并根据协程的名字分配优先级，最后将其放入CR_GROUP的协程队列中。

### 7.4 基于协程的通信架构设计

#### 7.4.1 Cache_buffer

为实现协程任务处理与分布式通信中间件的协同运行，设计了一套数据缓存与分发机制。核心组件 `Cache_buffer` 用于存储从 `Receiver` 读取的数据，其结构为环形队列，队列中的每个元素对应一条消息数据，具体设计如图所示。基于 `Cache_buffer`，进一步构造了 `ChannelBuffer`，采用 `<channel_id, Cache_buffer>` 键值对形式，使每个 `channel` 具备独立的数据缓存能力。

![图 62](assets/cyberrt_analysis/image_062.png)

#### 7.4.2 ChannelBuffer

![图 63](assets/cyberrt_analysis/image_063.png)

- `ChannelBuffer` 是对 `CacheBuffer` 的包装，提供了三个函数用于操控内部包含的这个 `ChannelBuffer` `Fetch` 用于取出指定index位置的数据， `Latest` 用于获取 `CacheBuffer` 最新添加的数据， `FetchMulti` 用于获取指定个数的一堆数据。

- 每个 `ChannelBuffer` 都会和一个确定的 `channel_id_` 对应，即一个 `channel_id_` 和一个 `Cache_buffer` 组成一队

#### 7.4.3 DataNotifier

![图 64](assets/cyberrt_analysis/image_064.png)

- `DataNotifier` 内部维护了一个 `map` `map` 的索引为 `channel_id`，值为一个 `vector`，这个 `vector` 内部会保存很多个 `Notifier` `Notifier` 实际上就是一个函数

- `DataNotifier` 提供了一个 `AddNotifier` 函数来向对应 `channel_id` `NotifyVector` 添加 `Notifier`

- `DataNotifier` 提供了一个 `Notify` 函数，函数参数为 `channel_id`，此函数会把对应的 `NotifyVector` 中保存的 `Notifier` 函数遍历执行一遍

#### 7.4.4 协程通信流程

在CyberRT的设计中，订阅方被封装为节点（Node）中的Subscriber。每个Subscriber创建时生成一个协程（CRoutine），用于处理来自Publisher的数据，其通信架构如图所示。同时，每个Subscriber创建时同步生成一个协程，并绑定一个DataVistor对象。DataVistor内部维护一个ChannelBuffer，协程通过回调函数持续尝试从中提取数据。若ChannelBuffer为空，协程调用Yield()函数切换至等待状态；若提取到数据，则执行Subscriber的回调逻辑，处理完成后再次调用Yield()切换。

![图 65](assets/cyberrt_analysis/image_065.png)

数据分发由DataDispatcher负责，其设计为全局单例对象。当DataVistor创建时，会根据对应的channel将其ChannelBuffer的读写权限注册至DataDispatcher。Transport层的Receiver接收到某channel的数据后，DataDispatcher将数据填充至该channel对应的ChannelBuffer，供协程后续处理。这种机制通过集中式分发与权限注册，实现了数据从接收到处理的有序传递。
