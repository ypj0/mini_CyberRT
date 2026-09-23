# Component 组件模型

## 1. CMW 与本项目的关系

CMW 仓库中的 `component` 只保留了 `ComponentBase` 的占位声明，`component.h`
和 `TimerComponent` 没有实际实现。因此这里不是逐行移植 CMW，而是在保留
CMW 命名和配置结构的基础上，参考原版 CyberRT 补齐一个能在当前项目运行的
组件层。

组件的职责是：程序继承一个组件类，实现初始化逻辑和 `Proc`；框架创建 Node、
订阅 Channel、等待消息并调度 `Proc`。

## 2. 组件层次

```text
ComponentBase
├── Component<NullType>             无消息参数组件
├── Component<M0>                   单消息组件
├── Component<M0, M1>               两消息融合组件
├── Component<M0, M1, M2>           三消息融合组件
├── Component<M0, M1, M2, M3>       四消息融合组件
└── TimerComponent                  周期触发组件
```

`ComponentBase` 统一管理：

- 当前组件拥有的 `Node`。
- 配置文件路径和 flag 文件路径。
- 订阅者列表。
- 后台 DataProcessor 协程任务。
- 不可重复执行的关闭过程。

## 3. 配置结构

`config::ComponentConfig` 保存：

- `name`：组件创建的 Node 名称。
- `config_file_path`：组件自身配置的文件路径。
- `flag_file_path`：保留的 flag 文件路径。
- `readers`：组件订阅的 Channel 列表。

每个 `ReaderConfig` 包含：

- `channel_name`
- `qos_profile`
- `pending_queue_size`

`TimerComponentConfig` 在组件配置基础上增加 `interval`，单位为毫秒。

相对路径会以 `common::WorkRoot()` 为根目录拼接；绝对路径保持不变。

## 4. 初始化和运行流程

以两消息组件为例：

```text
Component::Initialize
→ 校验 readers 数量
→ CreateNode(config.name)
→ LoadConfigFiles
→ 调用派生类 Init()
→ 创建 DataVisitor<M0, M1>
→ 在 CoroutineRuntime 中创建 DataProcessor 协程
→ 为 M0、M1 创建无回调 Subscriber
→ 消息到达 DataDispatcher
→ DataVisitor 以 M0 为主触发源融合 M1 最新值
→ DataProcessor 调用 Proc(M0, M1)
```

先启动 DataProcessor，再创建 Subscriber，可以缩小“接收已经启动但访问者尚未
注册”的窗口。

数据融合使用项目已有的 `DataVisitor + AllLatest`，与普通 Subscriber 共享同一
套 DataDispatcher，不重新实现第二套消息缓存。

## 5. 为什么保留 Subscriber

组件最终仍然通过 `Subscriber<MessageT>` 创建 Receiver、加入拓扑并启动传输
后端。组件层不直接创建 RTPS/SHM Receiver，因此切换通信后端时组件代码不需要
变化。

多消息组件中的 Subscriber 不设置业务回调，它们负责：

- 注册 Channel 拓扑；
- 启动对应 Receiver；
- 把收到的消息写入 DataDispatcher。

真正的融合读取由组件自己的 DataVisitor 完成。

## 6. Proc 的执行线程

`Proc` 不在 RTPS/SHM 接收线程上执行，而是在 `CoroutineRuntime` 的 worker
上执行：

```text
Receiver
→ DataDispatcher
→ DataNotifier
→ DataProcessor 协程恢复
→ Proc
```

因此转发后接口和业务处理线程被协程调度边界隔开。

组件只保存普通函数任务吗？不是。DataProcessor 使用项目现有的 C++20 无栈
协程：`RunDataProcessor` 在 `DataWait` 挂起，数据到达后才通过 Executor 恢复。
它不会为一个等待中的组件长期占用 worker 线程。

## 7. GetProtoConfig

组件实现自身往往需要额外配置。`GetProtoConfig<ProtoConfig>` 从
`config_file_path` 读取内容：

1. 先按二进制 Protobuf 解析。
2. 失败后再按 protobuf TextFormat 解析。

因此 `.conf` 中既可以是序列化后的二进制消息，也可以是可读文本：

```text
class_name: "UnitTest"
case_name: "component"
```

返回 false 表示文件不存在、无法读取，或者两种格式都无法解析。

## 8. 关闭顺序

`Shutdown()` 只成功执行一次。顺序是：

1. 原子地设置 shutdown 标记，禁止 `Proc` 继续执行。
2. 请求 DataProcessor 协程停止。
3. 等待协程退出；超时后强制取消并继续等待。
4. 调用派生类的 `Clear()`。
5. 关闭全部 Subscriber。
6. 释放 Node。

先停止处理器，再关闭订阅端，可以避免组件资源已经被清理时仍有回调访问。

## 9. TimerComponent

`TimerComponent` 的 `Proc()` 没有消息参数，由定时线程按 `interval` 毫秒调用。

```text
构造定时线程
→ 条件变量等待 interval
→ 调用 Process
→ Process 检查 shutdown 后调用 Proc
→ 重复
```

等待使用条件变量，因此 `Shutdown()` 可以立即唤醒线程，不需要等完当前周期。
`Proc` 抛出的异常会被捕获和记录，不会逃出线程导致 `std::terminate`。

`TimerComponent` 为每个组件创建一个定时线程。项目没有引入原版 CyberRT 的
共享时间轮，因为当前功能只需要周期触发；如果以后组件数量很多，可以把这里的
驱动替换成共享 TimerService，而不改变 `TimerComponent` 的接口。

不要在 `Proc()` 内同步调用组件自身的 `Shutdown()`。关闭过程需要 join 当前
定时线程，自己等待自己无法完成；应由外部生命周期线程执行关闭。

## 10. 测试覆盖

`tests/component_test.cpp` 覆盖：

- 单 Channel 消息通过 DataVisitor 协程进入 `Proc`。
- `GetProtoConfig` 读取 TextFormat Protobuf 文件。
- `TimerComponent` 按周期触发并检查间隔。
- 双 Channel 以主 Channel 触发融合。
- 三路和四路组件模板能够完成初始化与关闭。
