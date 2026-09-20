# 性能事件缓存

## 1. 功能定位

性能事件缓存记录消息在传输和调度过程中的时间点。它不参与业务数据传输，
只把“哪个 Channel、哪个消息序号、在什么时刻到达哪个阶段”写入异步队列，
由后台线程统一输出。

CMW 定义了传输和调度两类事件，但原实现中的缓存默认关闭，也没有把配置读取
补完整。本项目的实现保留相同的事件类型、阶段枚举和文本格式，并补齐：

- 显式配置和进程级单例入口。
- 固定容量、非阻塞的异步队列。
- 队列满时丢弃事件和丢弃计数。
- 关闭前排空已入队事件。
- 调度事件写入接口。

## 2. 事件模型

`EventBase` 保存三种公共字段：

- `etype`：事件大类。
- `eid`：事件大类中的具体阶段。
- `stamp`：调用方传入的时间戳。

`EventType` 分为：

| 类型 | 数值 | 用途 |
| --- | --- | --- |
| `SCHED_EVENT` | 0 | 协程任务调度 |
| `TRANS_EVENT` | 1 | 消息传输阶段 |
| `TRY_FETCH_EVENT` | 3 | 保留给数据竞争/尝试获取统计 |

`TransPerf` 表示一条消息从发送到回调经过的阶段，包括
`TRANSMIT_BEGIN`、`SERIALIZE`、`SEND`、`MESSAGE_ARRIVE`、`OBTAIN`、
`DESERIALIZE`、`DISPATCH`、`NOTIFY`、`FETCH`、`CALLBACK` 和
`TRANS_END`。

`TransportEvent` 输出格式与 CMW 一致：

```text
etype	eid	channel_name	msg_seq	stamp	adder
```

`SchedEvent` 输出调度任务 ID、协程状态、processor 编号和 stamp：

```text
etype	eid	coroutine_id	coroutine_state	processor_id	stamp
```

每个字段之间使用制表符，每条事件占一行。

## 3. 异步写入流程

```text
Transmitter::Transmit
→ PerfEventCache::AddTransportEvent
→ 构造 TransportEvent
→ BoundedQueue<shared_ptr<EventBase>>::Enqueue
→ 后台输出线程 WaitDequeue
→ SerializeToString
→ 写入 ofstream
→ 达到 flush_threshold 后 flush
```

业务线程不执行文件写入，也不会等待后台线程处理上一条事件。

队列入队使用非阻塞 `Enqueue`。队列已满时，新事件直接丢弃并增加
`DroppedEvents()`。性能采集不能阻塞实际消息发送，因此这条路径不等待空间，
也不把异常抛回业务线程。

## 4. 配置

`PerfEventConfig` 包含：

| 字段 | 含义 | 默认值 |
| --- | --- | --- |
| `enabled` | 是否创建队列、线程和文件 | false |
| `file_path` | 事件输出路径 | `cyber_perf.data` |
| `queue_size` | 等待事件数量上限 | 8192 |
| `flush_threshold` | 多少条事件执行一次 flush | 512 |

路径中的空格会替换为 `_`，冒号会替换为 `-`，与 CMW 一致。

使用进程级实例时有两种方式：

```cpp
cyber::event::PerfEventConfig config;
config.enabled = true;
config.file_path = "/tmp/cyber_perf.data";
cyber::event::PerfEventCache::Configure(config);
```

也可以在启动进程前设置：

```bash
CYBER_PERF_ENABLE=1 CYBER_PERF_FILE=/tmp/cyber_perf.data ./program
```

`Configure` 必须在性能事件真正使用前调用。已经启动的队列不会在运行中替换
配置，避免正在等待的后台线程失去原队列对象。

需要独立配置多个调试场景时，可以直接构造 `PerfEventCache(config)`。

## 5. 与 Transmitter 的连接

`Transmitter::Transmit(message)` 计算出 `sender_id` 和消息序号后，在进入具体
后端前记录一次 `TRANSMIT_BEGIN`：

```text
Transmitter::Transmit
→ 生成 seq_num
→ AddTransportEvent(TRANSMIT_BEGIN, channel_id, seq_num)
→ RtpsTransmitter / ShmTransmitter / InProcessTransmitter
```

缓存默认关闭，所以这个调用只读取一个原子状态并立即返回。启用后，即使事件
队列已满，也只是少一次采样，不影响后端发送结果。

## 6. 关闭顺序

`Shutdown()` 的顺序如下：

1. 设置 shutdown 标记，阻止新的入队。
2. 调用 `BreakAllWait` 唤醒后台线程。
3. 后台线程对队列做非阻塞排空，把已入队事件写到文件。
4. join 后台线程。
5. flush 并关闭文件。

队列因为 `BreakAllWait` 已经不能继续阻塞等待，所以关闭只排空已经成功入队的
事件，不使用会无限等待的 `WaitDequeue`。

`Shutdown` 可以安全重复调用。

## 7. 测试覆盖

`tests/perf_event_test.cpp` 验证：

- `TransportEvent` 和 `SchedEvent` 的固定文本格式。
- 传输阶段名称转换。
- 多条事件异步写入和关闭前 flush。
- 调度事件写入。
- 默认关闭时不创建文件。
- 单例在首次使用前通过 `Configure` 启动。
