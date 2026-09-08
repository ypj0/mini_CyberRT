# CMW Blocker：最近消息保存与观察模式

`Blocker` 来自 CMW，不是原版 CyberRT 的基础组件。它存在的原因是 CMW 的
`Subscriber` 不仅支持回调，还支持业务主动读取最近收到的消息。

实现位于：

- `blocker/blocker.h`
- `blocker/blocker_manager.h`

## Blocker 和 CacheBuffer 有什么区别

两者都保存最近消息，但使用方式不同。

`CacheBuffer` 面向订阅者的连续读取。每个订阅者有读取下标，`Fetch` 根据下标
取消息，数据被覆盖时能够判断“读取慢了”。

`Blocker` 面向 CMW 风格的观察接口。它维护两份队列：

```text
published_msg_queue：最近收到的消息
observed_msg_queue：业务调用 Observe 后看到的快照
```

这样可以区分：

- 新消息已经收到，但业务还没有调用 `Observe`；
- 业务已经观察过的历史消息；
- 当前保存容量和最新/最旧消息。

## 发布和观察

每次 `Publish()` 会做两件事：

```text
1. 把消息放到 published 队列头部
2. 调用当前注册的 Blocker 回调
```

队列满后从尾部删除最旧消息，因此容量只限制最近历史。

`Observe()` 不移动消息，而是把整个 published 队列复制到 observed 队列：

```text
Publish(1)、Publish(2)、Publish(3)

published：[3, 2, 1]
observed ：[]

Observe()

published：[3, 2, 1]
observed ：[3, 2, 1]
```

之后调用者可以读取：

- `GetLatestObserved()`：最新观察消息
- `GetOldestObservedPtr()`：最旧观察消息
- `ObservedBegin()` / `ObservedEnd()`：遍历观察队列

在拉取模式中，`Observe()` 相当于“把当前发布窗口提交成一帧可读快照”。

## 回调订阅和观察队列互不影响

`Blocker::Subscribe()` 注册的是发布回调，消息进入 `Publish()` 时会立即触发。

即使没有调用 `Observe()`，发布回调仍会执行；即使没有注册回调，
`published/observed` 队列仍然可以使用。

回调表在调用前会复制到局部变量，随后在锁外执行。因此订阅回调中再次调用
`Subscribe()` 或 `Unsubscribe()` 不会和通知过程形成死锁。

## 容量控制

`BlockerAttr` 保存 Channel 名称和最大历史数量。

`set_capacity()` 会立即裁剪 `published` 队列，但不会隐式裁剪已经观察到的
`observed` 快照。这个行为与 CMW 保持一致：已经交给读取者的历史保持稳定，
容量变化主要影响后续发布。

容量为 0 时，消息不会进入 published 队列。

## BlockerManager

`BlockerManager` 是进程级 Channel 注册表：

```text
channel_name → 一个 Blocker<T>
```

它提供：

- 按 Channel 发布
- 按 Channel 注册和取消回调
- 获取或创建 Blocker
- 批量 `Observe()`
- `Reset()` 清理所有 Blocker 和历史

如果同一个 Channel 先以 `Blocker<int>` 创建，再尝试用
`Blocker<std::string>` 获取，类型转换会失败并返回 nullptr。这样不会因为
Channel 名称相同而把两种不兼容的消息混进一个队列。

## 与 CMW Subscriber 的关系

CMW 的 `Subscriber` 同时使用两条路径：

```text
Receiver 收到消息
→ Subscriber::Enqueue
→ Blocker::Publish
   ├── 保存最近历史，供 Observe 拉取
   └── 触发用户回调
```

后续实现 Node 和 Subscriber 时，Blocker 会直接负责 CMW 的：

- `Observe()`
- `ClearData()`
- `Empty()`
- `HasReceived()`
- `GetLatestObserved()`
- 历史深度设置

## 当前边界

当前 Blocker 不依赖 Transport、Node 或序列化方案。

它保存的是已构造好的 `shared_ptr<T>`。消息怎样从网络或进程间传输到达这里，
由后续 Subscriber/Transport 决定。

当前保留 CMW 的迭代器接口，但迭代器本身不持有队列锁。调用方遍历
`ObservedBegin/End` 时应避免其他线程同时调用 `Observe/ClearObserved`。

## 测试覆盖

新增 `tests/blocker_test.cpp`，覆盖：

- Published/Observed 队列关系
- 最新和最旧消息读取
- 容量裁剪和零容量
- 重复订阅和非法回调
- 回调中取消订阅不会死锁
- BlockerManager 按 Channel 共享
- 同 Channel 类型不匹配保护
- Manager 批量 Observe 和 Reset

## 面试问题

### 1. Blocker 为什么不直接复用 CacheBuffer？

CacheBuffer 使用读取下标，强调多个订阅者各自推进；Blocker 同时维护发布窗口
和观察快照，并支持回调订阅，语义更接近 CMW Subscriber 的历史数据接口。

### 2. 为什么 Publish 和 Observe 需要两份队列？

发布线程不断写入新消息时，读取者希望某一次观察拿到稳定快照。分开
published 和 observed 后，不必让读取者与每个新发布直接竞争同一份历史。

### 3. 为什么回调在锁外执行？

回调可能再次修改订阅表，也可能执行较慢的用户逻辑。锁外执行避免重入死锁，
并缩短 Blocker 内部临界区。

### 4. Blocker 容量满了如何处理？

删除最旧消息并保留最新消息。它不会阻塞发布者，也不会无限增长内存。
