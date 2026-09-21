# CMW 基础运行信息

CMW 的 Node、Publisher、Subscriber 和拓扑层都依赖一组通用元数据，本部分提供最小的 CMW 对齐实现。

## RoleAttributes

`RoleAttributes` 描述拓扑中的一个通信角色：

```text
Host / 进程信息
Node 名称和 Node ID
Channel 名称和 Channel ID
QoS 配置
角色自身的 endpoint ID
消息类型名称
```

Node 创建 Publisher 或 Subscriber 时会继承 Node 的 Host、进程和 Node 信息，再根据 Channel 名称生成相同的 `channel_id`。

这样，同一进程中的发布者和订阅者即使分别创建，只要 Channel 名称相同，就会得到同一个 Channel ID。

CMW 的 RoleAttributes 通过自定义 Serializable 序列化。本项目的消息序列化已经采用原版 CyberRT Protobuf，因此这里只保留 CMW 的元数据结构和语义，不让拓扑元数据反向依赖某一种序列化实现。

## QosProfile

QoS 保存消息传递期望：

- History：保留最近消息还是全部消息
- Depth：历史深度
- Reliability：可靠传输或尽力而为
- Durability：临时本地保存或易失
- 消息大小和发送速率提示

当前它们先作为传输配置传递。进程内通信直接使用其中的深度控制；后续接入 DDS 或共享内存时再映射到具体后端。

## GlobalData

`GlobalData` 是进程级基础信息入口：

```text
HostName / HostIp / ProcessId
Node name  ↔ Node ID
Channel name ↔ Channel ID
Task name ↔ Task ID
ProcessGroup / ComponentNums
config::CmwConfig 调度与传输配置
```

CMW 使用 `std::hash` 和原子哈希表维护名称与 ID。当前实现采用固定的 FNV-1a 64 位哈希，发生名称碰撞时通过线性探测分配新 ID，并用互斥锁保护正向、反向映射。

使用固定哈希算法而不是依赖 `std::hash` 的内部实现，可以让同一名称在不同构建之间保持相同的基础 ID。

注册接口是幂等的：

```text
RegisterChannel("/chatter")
RegisterChannel("/chatter")
```

两次调用返回同一个 ID。通过反向接口可以取得原始名称。

`GlobalData` 创建时会依次尝试：

1. `CYBER_CONFIG_PATH` 指定的文件。
2. `CMW_PATH/conf/cmw.pb.conf`。
3. 项目源码目录中的默认 `conf/cmw.pb.conf`。

配置文件不存在时保留结构体默认值，不阻止进程启动。`LoadConfigFile` 先解析到
临时对象，完整成功后才替换当前配置，解析失败不会留下半份配置。

## 配置解析

`config/cmw_conf.h` 定义 `CmwConfig`，包含 `scheduler_conf` 和
`transport_conf`。字段布局与 CMW 配置一致：

- `policy`：`classic` 或 `choreography`。
- `default_proc_num`：默认线程数。
- `max_task_queue_size`：调度任务队列上限。
- `threads`、`classic_conf.groups`：线程资源和 Classic 任务组。
- `choreography_conf`：固定 processor、公共 pool 和对应任务。
- `transport_conf`：默认后端、共享内存配置，以及同进程/跨进程/跨主机的
  通信模式。

传输模式既接受字符串，也接受 CMW 的数字枚举：

| CMW 数字 | 字符串 | 项目枚举 |
| --- | --- | --- |
| 0 | `hybrid` | `kHybrid` |
| 1 | `intra` / `intra_process` | `kIntraProcess` |
| 2 | `shm` | `kShm` |
| 3 | `rtps` | `kRtps` |

数字到项目枚举的映射按 CMW 含义进行，而不是直接使用数字强转，因为两个
项目的枚举值顺序不同。

解析使用 nlohmann/json 3.11.3。`GetCmwConfFromString` 和
`GetCmwConfFromFile` 捕获类型错误、缺字段错误和语法错误，统一返回 false。

`TaskManager::Instance()` 首次创建时读取 `GlobalData::Config()` 中的
`scheduler_conf`；`InstanceWithConfig` 和直接构造 `TaskManager(config)`
用于显式配置。

## 通用工具

`common/environment.h` 提供：

- `GetEnv(name, default)`：读取环境变量，空值按未设置处理。
- `WorkRoot()`：优先 `CMW_PATH`，其次 `CYBER_PATH`，默认 `/cmw`。

`common/file.h` 提供文件名提取、路径拼接和存在性检查。提取扩展名时不会把
`.profile` 这类隐藏文件当成只有扩展名。

`common/util.h` 提供：

- `Hash`：与 GlobalData 相同的 FNV-1a 64 位哈希。
- `ToInt`：使用 `std::from_chars` 解析整数；空串、尾随字符和溢出都返回
  默认值。

## State

`state.h` 提供进程生命周期状态：

```text
STATE_UNINITIALIZED
→ STATE_INITIALIZED
→ STATE_SHUTTING_DOWN
→ STATE_SHUTDOWN
```

并提供：

- `OK()`：进程是否已经正常初始化
- `IsShutdown()`：是否正在关闭或已经关闭
- `WaitForShutdown()`：阻塞等待关闭状态
- `AsyncShutdown()`：向当前进程发送 SIGINT

状态值使用原子变量，Transport、Scheduler 和 Node 可以无锁读取。

## 当前边界

这一层不依赖 Node、Transport 或 Protobuf 消息，但配置解析使用 nlohmann/json
读取文件。

它只解决“我是谁、我有哪些名称到 ID 的映射、当前进程是否还在运行”。Publisher、Subscriber 和拓扑管理会把这些信息填入 RoleAttributes。

## 测试覆盖

`tests/common_infrastructure_test.cpp` 覆盖：

- RoleAttributes 和 QoS 默认值
- GlobalData 单例
- Host、IP 和进程 ID 初始化
- Node、Channel、Task 的稳定 ID 注册
- 双向 ID 查询
- 不同名称得到不同 ID
- 进程状态切换
- JSON 中 Classic、Choreography 和 Transport 配置解析
- 损坏 JSON 不修改已有配置
- GlobalData 原子替换配置文件
- 路径、环境变量、稳定哈希和整数边界解析
