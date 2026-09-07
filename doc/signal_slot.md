# CyberRT Signal、Slot、Connection 信号槽源码讲解

本文按照 `cyber/base/signal.h` 的源码说明实现。内容只解释源码目标、结构、调用流程和边界行为，不讨论缺陷或改进方案。

## 1. 信号槽要实现什么

信号槽用于在事件发生时调用一组已经注册的回调。

源码需要提供：

- 注册回调，称为连接槽。
- 一次触发，按顺序调用所有已连接槽。
- 携带任意数量和类型的参数。
- 查询某个槽是否仍然连接。
- 断开单个连接。
- 断开全部连接。
- 在触发过程中允许连接和断开操作。
- 使用互斥锁保护信号内部的槽列表。

接口使用方式：

```cpp
Signal<int, int> signal;

auto connection = signal.Connect(
    [](int lhs, int rhs) {
      Process(lhs, rhs);
    });

signal(1, 2);
```

`Connect` 注册回调，`signal(1, 2)` 触发所有已连接槽。

## 2. 信号、槽和连接的定义

三个核心类：

```text
Signal<Args...>
    保存槽列表，并负责触发

Slot<Args...>
    保存一个回调和连接状态

Connection<Args...>
    表示一次连接，用于查询和断开槽
```

类型关系：

```text
Signal
  └── std::list<std::shared_ptr<Slot>>
                              │
                              ├── std::function<void(Args...)>
                              └── connected_

Connection
  ├── shared_ptr<Slot>
  └── Signal*
```

所有权关系：

```text
Signal 拥有槽列表
Signal 和 Connection 共同持有 shared_ptr<Slot>
Slot 拥有 std::function 回调
```

## 3. 一次信号触发做什么

Signal 可以像函数一样调用：

```cpp
signal(args...);
```

它执行：

```text
1. 加锁复制当前槽列表
2. 解锁
3. 按列表顺序调用槽
4. 清理已经断开的槽
```

复制槽列表是信号槽实现的核心步骤。

## 4. Signal 类的框架

```cpp
template <typename... Args>
class Signal {
 public:
  using Callback = std::function<void(Args...)>;
  using SlotPtr = std::shared_ptr<Slot<Args...>>;
  using SlotList = std::list<SlotPtr>;
  using ConnectionType = Connection<Args...>;

  Signal();
  virtual ~Signal();

  void operator()(Args... args);
  ConnectionType Connect(const Callback& callback);
  bool Disconnect(const ConnectionType& connection);
  void DisconnectAllSlots();

 private:
  void ClearDisconnectedSlots();

  SlotList slots_;
  std::mutex mutex_;
};
```

### `slots_`

保存当前 Signal 管理的一组槽。

使用 `std::list` 表示，插入和删除元素时不要求其他元素连续存储。

### `mutex_`

保护 `slots_` 的并发访问：

- Connect 插入槽。
- Disconnect 标记槽。
- DisconnectAllSlots 清空槽。
- ClearDisconnectedSlots 删除槽。
- operator() 复制槽快照。

### 可变参数模板

```cpp
template <typename... Args>
class Signal;
```

`Args...` 直接组成回调签名：

```cpp
using Callback = std::function<void(Args...)>;
```

例如：

```cpp
Signal<int, const std::string&>
```

对应：

```cpp
std::function<void(int, const std::string&)>
```

`Args` 保留引用类型，因此大对象可以通过引用传递。

## 5. Slot 类的框架

```cpp
template <typename... Args>
class Slot {
 public:
  using Callback = std::function<void(Args...)>;

  Slot(const Slot& another);
  explicit Slot(const Callback& callback, bool connected = true);

  void operator()(Args... args);
  void Disconnect();
  bool connected() const;

 private:
  Callback cb_;
  bool connected_ = true;
};
```

Slot 保存两个字段：

### `cb_`

业务回调函数。

允许为空。

### `connected_`

当前槽是否处于连接状态。

默认构造为 true。

## 6. Slot 如何执行回调

```cpp
void operator()(Args... args) {
  if (connected_ && cb_) {
    cb_(args...);
  }
}
```

执行前检查两个条件：

```text
connected_ == true
cb_ 不为空
```

条件成立时执行：

```cpp
cb_(args...);
```

因此：

- 已断开槽不调用回调。
- 空回调不调用。
- 空回调不会触发 `std::bad_function_call`。

## 7. Slot 断开

```cpp
void Disconnect() {
  connected_ = false;
}
```

断开操作只修改状态：

```text
connected_ = false
```

Slot 对象本身仍然存在，回调也仍然保存在 `cb_` 中。

断开后的 Slot 仍然可以查询状态：

```cpp
slot.connected();
```

返回 false。

## 8. Connection 类的框架

```cpp
template <typename... Args>
class Connection {
 public:
  using SlotPtr = std::shared_ptr<Slot<Args...>>;
  using SignalPtr = Signal<Args...>*;

  Connection();

  bool HasSlot(const SlotPtr& slot) const;
  bool IsConnected() const;
  bool Disconnect();

 private:
  SlotPtr slot_;
  SignalPtr signal_;
};
```

Connection 保存：

### `slot_`

本次连接对应的槽。

### `signal_`

槽所属的 Signal。

`signal_` 是裸指针，Connection 不拥有 Signal。

## 9. Connection 判断槽身份

```cpp
bool HasSlot(const SlotPtr& slot) const {
  if (slot != nullptr && slot_ != nullptr) {
    return slot_.get() == slot.get();
  }
  return false;
}
```

它比较两个 `shared_ptr` 管理的对象地址：

```cpp
slot_.get() == slot.get()
```

地址相同表示是同一个 Slot。

## 10. Connection 查询连接状态

```cpp
bool IsConnected() const {
  if (slot_) {
    return slot_->connected();
  }
  return false;
}
```

Connection 本身没有单独的 connected 字段。

连接状态来自：

```cpp
slot_->connected()
```

如果 `slot_` 为空，直接返回 false。

## 11. Connect 的完整流程

```cpp
ConnectionType Signal::Connect(const Callback& callback) {
  auto slot = std::make_shared<Slot<Args...>>(callback);

  {
    std::lock_guard<std::mutex> lock(mutex_);
    slots_.emplace_back(slot);
  }

  return ConnectionType(slot, this);
}
```

执行步骤：

```text
1. 创建 Slot
2. Slot 保存回调
3. 加锁
4. 将 shared_ptr<Slot> 放入 slots_
5. 解锁
6. 返回 Connection
```

Connect 之后：

```text
Signal.slots_ 保存一个 shared_ptr<Slot>
Connection.slot_ 保存同一个 shared_ptr<Slot>
```

同一个回调调用 Connect 两次，会创建两个不同的 Slot 和两个 Connection。

## 12. 信号触发的完整流程

```cpp
void Signal::operator()(Args... args) {
  SlotList local;

  {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& slot : slots_) {
      local.emplace_back(slot);
    }
  }

  if (!local.empty()) {
    for (auto& slot : local) {
      (*slot)(args...);
    }
  }

  ClearDisconnectedSlots();
}
```

### 第一步：加锁复制槽列表

```cpp
std::lock_guard<std::mutex> lock(mutex_);
for (auto& slot : slots_) {
  local.emplace_back(slot);
}
```

复制的是 `shared_ptr`：

```text
slots_ 中的 shared_ptr 强引用计数增加
local 中的 shared_ptr 强引用计数增加
```

因此触发快照持有 Slot 的生命周期。

### 第二步：释放锁

大括号结束后，`lock_guard` 析构，mutex 解锁。

### 第三步：执行回调

```cpp
for (auto& slot : local) {
  (*slot)(args...);
}
```

执行回调时没有持有 Signal 的 mutex。

### 第四步：清理断开槽

回调完成后：

```cpp
ClearDisconnectedSlots();
```

Signal 列表中已经断开的槽被删除。

## 13. 为什么触发前要复制列表

如果直接遍历 `slots_` 并调用回调：

```cpp
for (auto& slot : slots_) {
  (*slot)(args...);
}
```

回调内部如果调用 Connect 或 Disconnect，会修改 `slots_`。

源码通过复制快照，得到两个结果：

1. 回调执行期间不持有 Signal mutex。
2. 回调内部可以调用 Connect 和 Disconnect。

快照中的 `shared_ptr` 也保证 Slot 在执行回调期间保持存活。

## 14. 触发期间的连接行为

假设触发开始时有：

```text
slots_ = [slot1, slot2]
local  = [slot1, slot2]
```

slot1 的回调执行期间新增 slot3：

```text
slots_ = [slot1, slot2, slot3]
local  = [slot1, slot2]
```

本次触发只遍历 local，因此 slot3 不参与当前触发。

slot3 会在下一次 Signal 调用时进入新的快照。

## 15. 触发期间的断开行为

假设：

```text
local = [slot1, slot2, slot3]
```

slot1 的回调断开 slot3：

```text
slot3.connected_ = false
```

local 中仍保存 slot3，但执行到 slot3 时：

```cpp
if (connected_ && cb_) {
  cb_(args...);
}
```

因为 connected_ 为 false，slot3 的回调不执行。

如果断开的是当前正在执行的 slot1：

```text
slot1 的回调已经开始
```

本次函数调用继续完成。

后续触发不会执行 slot1。

## 16. Disconnect 的完整流程

```cpp
bool Signal::Disconnect(const ConnectionType& connection) {
  bool find = false;

  {
    std::lock_guard<std::mutex> lock(mutex_);

    for (auto& slot : slots_) {
      if (connection.HasSlot(slot)) {
        find = true;
        slot->Disconnect();
      }
    }
  }

  if (find) {
    ClearDisconnectedSlots();
  }

  return find;
}
```

执行步骤：

```text
1. 加锁
2. 遍历 slots_
3. 比较 Connection 与每个 Slot 的地址
4. 找到后调用 Slot::Disconnect
5. 解锁
6. 从 slots_ 中删除断开槽
7. 返回是否找到
```

查找复杂度为：

```text
O(n)
```

因为需要遍历槽列表。

## 17. Connection 自己断开

```cpp
bool Connection::Disconnect() {
  if (signal_ && slot_) {
    return signal_->Disconnect(*this);
  }
  return false;
}
```

只有 Signal 和 Slot 都存在时才调用 Signal。

以下情况直接返回 false：

- Connection 默认构造。
- Connection 没有 Signal。
- Connection 没有 Slot。

## 18. DisconnectAllSlots

```cpp
void Signal::DisconnectAllSlots() {
  std::lock_guard<std::mutex> lock(mutex_);

  for (auto& slot : slots_) {
    slot->Disconnect();
  }

  slots_.clear();
}
```

执行步骤：

```text
1. 加锁
2. 所有 Slot 标记 disconnected
3. 清空 slots_
```

Signal 析构函数调用：

```cpp
virtual ~Signal() {
  DisconnectAllSlots();
}
```

因此 Signal 销毁时会断开并清空自己的全部槽。

如果外部 Connection 仍持有 shared_ptr<Slot>，Slot 对象仍可能存活，但 connected_ 已经是 false。

## 19. ClearDisconnectedSlots

```cpp
void Signal::ClearDisconnectedSlots() {
  std::lock_guard<std::mutex> lock(mutex_);

  slots_.erase(
      std::remove_if(
          slots_.begin(),
          slots_.end(),
          [](const SlotPtr& slot) {
            return !slot->connected();
          }),
      slots_.end());
}
```

`remove_if` 把仍连接的 Slot 移到列表前部，并返回新逻辑结尾。

随后 `erase` 删除从新结尾到原结尾的槽。

源码在以下位置调用清理：

- Signal 触发结束。
- Disconnect 成功找到连接后。

## 20. Connection 的默认状态

```cpp
Connection()
    : slot_(nullptr),
      signal_(nullptr) {}
```

此时：

```cpp
IsConnected() == false
Disconnect() == false
```

`HasSlot(nullptr)` 返回 false。

## 21. Connection 的复制赋值

```cpp
Connection& operator=(const Connection& another) {
  if (this != &another) {
    slot_ = another.slot_;
    signal_ = another.signal_;
  }
  return *this;
}
```

赋值后，两个 Connection 保存相同的：

- `shared_ptr<Slot>`
- `Signal*`

上一条连接状态不会在这个赋值中被额外处理。

## 22. Connection 析构

```cpp
virtual ~Connection() {
  slot_ = nullptr;
  signal_ = nullptr;
}
```

Connection 析构只清空自己的两个指针。

它不调用 Signal::Disconnect。

因此槽是否继续保持连接，取决于 Signal 的 slots_ 和 Slot 的 connected_ 状态。

## 23. 参数和引用

模板参数直接决定回调函数签名：

```cpp
Signal<int, int>
std::function<void(int, int)>
```

```cpp
Signal<const Message&, const MessageInfo&>
std::function<void(const Message&, const MessageInfo&)>
```

CyberRT 实际源码使用引用参数传递消息：

```cpp
using MessageSignal =
    base::Signal<const Message&, const MessageInfo&>;
```

Connect 时：

```cpp
signal.Connect(
    [](const Message& message,
       const MessageInfo& info) {
      Process(message, info);
    });
```

触发时：

```cpp
signal(message, info);
```

回调参数是引用，不要求复制 message 和 info。

引用对象的有效期限由调用方保证。

## 24. Signal 自身不可复制

Signal 删除复制构造和复制赋值：

```cpp
Signal(const Signal&) = delete;
Signal& operator=(const Signal&) = delete;
```

原因是 Signal 内部包含：

- mutex。
- 唯一槽列表。
- Connection 中保存的 Signal 地址。

每个连接都绑定一个具体 Signal 对象。

## 25. 槽的执行顺序

Signal 使用：

```cpp
std::list<SlotPtr> slots_;
```

Connect 使用：

```cpp
slots_.emplace_back(slot);
```

因此触发快照中的槽顺序是 Connect 插入顺序。

如果依次连接：

```text
slot1
slot2
slot3
```

正常触发顺序也是：

```text
slot1
slot2
slot3
```

## 26. mutex 保护范围

`mutex_` 保护的是：

```cpp
slots_
```

受锁保护的步骤：

- Connect 插入槽。
- 触发前复制槽。
- Disconnect 查找并标记槽。
- DisconnectAllSlots 标记并清空。
- ClearDisconnectedSlots 删除断开项。

触发回调的 `for` 循环位于锁外。

Slot 的内部字段：

```cpp
cb_
connected_
```

是普通字段，不是 atomic，也没有在同一把 Signal mutex 外提供额外的独立同步。

## 27. 回调异常

Signal 触发循环：

```cpp
for (auto& slot : local) {
  (*slot)(args...);
}
```

没有 try/catch。

如果回调抛出异常：

```text
1. 当前 Signal::operator() 立即退出
2. 后续槽不再执行
3. 本次触发末尾的 ClearDisconnectedSlots 不执行
4. 异常传播给 Signal 的调用方
```

## 28. 完整运行示例

```cpp
Signal<int, int> signal;

int sum_a = 0;
auto connection_a = signal.Connect(
    [&sum_a](int lhs, int rhs) {
      sum_a = lhs + rhs;
    });

int sum_b = 0;
auto connection_b = signal.Connect(
    [&sum_b](int lhs, int rhs) {
      sum_b = lhs * rhs;
    });

signal(2, 3);
```

触发后的状态：

```text
sum_a == 5
sum_b == 6
```

断开 connection_b：

```cpp
connection_b.Disconnect();
```

`connection_b` 对应的 Slot：

```text
connected_ = false
```

再次触发：

```cpp
signal(4, 5);
```

结果：

```text
connection_a 的槽继续执行
connection_b 的槽被跳过
```

断开全部：

```cpp
signal.DisconnectAllSlots();
```

再次触发时，Signal 的槽列表为空，没有回调执行。

## 29. 面试标准问答

### Signal、Slot、Connection 分别负责什么？

Signal 保存槽列表并广播参数；Slot 保存回调和连接状态；Connection 是连接句柄，用于查询和断开对应 Slot。

### 为什么槽使用 shared_ptr？

Signal 列表、Connection 和触发快照都可能同时引用同一个 Slot。shared_ptr 保证槽在这些引用消失前保持存活。

### 为什么 Signal 触发前复制槽列表？

为了在锁内获得快照，之后释放锁执行用户回调。这样回调期间不持有 Signal mutex，并允许回调内部连接或断开。

### 触发期间新增的槽参与本次触发吗？

不参与。本次触发只遍历开始时生成的 local 快照，新槽在下一次触发时参与。

### 触发期间断开的槽会执行吗？

如果槽还没有开始执行，Slot::operator() 检查到 disconnected 后跳过；如果回调已经开始，本次调用继续。

### Connection 析构会自动断开吗？

源码中不会。Connection 析构只清空 slot_ 和 signal_ 指针。

### Disconnect 如何找到槽？

遍历 Signal 的 slots_，通过 `shared_ptr::get()` 比较对象地址，找到后调用 Slot::Disconnect。

### Signal 析构会发生什么？

调用 DisconnectAllSlots：所有 Slot 标记 disconnected，随后清空 slots_。

### 槽为什么保存在 std::list 中？

源码使用 list 保存 shared_ptr<Slot>，Connect 添加到尾部，触发快照保持插入顺序。

### 回调参数可以传引用吗？

可以。Signal<const Message&> 会生成 `std::function<void(const Message&)>`，触发时传递引用，不复制消息。

### 回调执行顺序是什么？

按 Connect 插入 slots_ 的顺序执行。

### 回调抛异常会怎样？

Signal 没有捕获异常。异常从 operator() 传出，后续槽不执行，末尾的 ClearDisconnectedSlots 也不执行。

## 30. 一分钟总结

> `Signal<Args...>` 保存一组 `shared_ptr<Slot<Args...>>`。每个 Slot 保存 `std::function<void(Args...)>` 回调和 connected 状态。Connect 创建 Slot，将 shared_ptr 加入 Signal 列表，并返回持有同一 Slot 和 Signal 地址的 Connection。Signal 的 operator() 在 mutex 内复制槽列表，释放 mutex 后按连接顺序执行回调，因此回调内部可以再次 Connect 或 Disconnect。Disconnect 按 Slot 地址找到连接，将 connected 置为 false，并从列表中清理断开槽。Signal 析构会断开全部槽。Connection 是查询和断开句柄，源码中的 Connection 析构不会自动断开。
