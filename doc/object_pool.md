# CyberRT ObjectPool、FOR_EACH 与 CCObjectPool

本文只讨论当前 CyberRT 源码中的三个文件：

- `cyber/base/for_each.h`
- `cyber/base/object_pool.h`
- `cyber/base/concurrent_object_pool.h`

目标是先建立完整心智模型，再掌握常见边界和面试追问。

## 1. 先理解对象生命周期的四个阶段

C++ 对象并不是“分配一块内存”就自动存在。完整过程是：

```cpp
void* storage = std::malloc(sizeof(T));
T* object = new (storage) T(args...); // 在这块内存上调用T的构造函数

object->Use();

object->~T();
std::free(storage);
```

四个阶段必须区分： 

1. 分配存储：`malloc/calloc`。
2. 开始生命周期：placement new。
3. 使用对象。
4. 结束生命周期并释放存储：显式析构，再 `free`。

普通 `new T` 同时完成第 1、2 步；`placement new` 只完成第二步，在storage指向的地址调用T构造函数，不重新分配内存。`delete` 同时完成第 4 步。对象池将分配和构造拆开，才能预先分配一组固定地址的存储，并反复使用。

## 2. 对象池解决的问题

固定容量对象池主要减少：

- 高频 `new/delete` 的分配器开销。
- 分配器锁竞争。
- 堆碎片。
- 分配延迟波动。
- 节点地址分散造成的缓存局部性下降。

代价是：

- 容量固定，耗尽后不能自动扩容。
- 必须约定对象状态如何重置。
- 必须管理对象、池和 `shared_ptr` 的生命周期。
- 并发场景需要额外同步。
- 错误归还会破坏 free list。

对象池不是通用分配器的完全替代品。它适合生命周期短、分配频繁、对象类型稳定、数量有上界的场景。

## 3. `Node` 与 free list

两个池都使用类似结构：

```cpp
struct Node {
  T object;
  Node* next;
};
```

物理布局可以理解为：

```text
Node
┌──────────────── T object ────────────────┬──── Node* next ────┐
└──────────────────────────────────────────┴────────────────────┘
```

当节点空闲时，`next` 指向下一个空闲节点。

```text
free_head_ -> node1 -> node2 -> node3 -> nullptr
```

当节点被借出后，它不再属于 free list。用户通过 `shared_ptr<T>` 使用其中的 `object`。

节点重新归还时：

```cpp
node->next = free_head_;
free_head_ = node;
```

这是 LIFO 空闲链表：最后归还的对象通常最先再次借出。

### 对象使用期间不能留在 free list

如果节点被借出后仍留在 free list，另一个线程或调用者可能再次取得同一节点，两个所有者会同时修改同一个 `T` 对象，产生数据竞争或重复归还。

核心不变量：

```text
每个节点在任意时刻只能处于以下一种状态：
1. 空闲并出现在 free list 中
2. 被一个 shared_ptr 所有者借出 // 对象只被free_list借出一次，但这一次借出可以被多个shared_ptr引用共同持有
```

## 4. arena 和 `sizeof(Node)`

对象池一次分配连续存储：

```cpp
char* object_arena_ =
    static_cast<char*>(std::calloc(num_objects_, sizeof(Node)));
```

第 `i` 个节点地址：

```cpp
object_arena_ + i * sizeof(Node)
```

连续分配减少多次堆分配，但要求：

- `T` 的生命周期完全由池控制。
- 每个节点的地址在池销毁前保持不变。
- 分配到的存储满足 `T` 的对齐要求。

`calloc` 只保证适合普通基础对齐。如果 `T` 使用超对齐，例如：

```cpp
struct alignas(128) T {};
```

普通 `calloc` 不保证满足 128 字节对齐，应使用 aligned allocation。

## 5. 原版 `Node` 布局的严格 C++ 问题

原版先取得一块 `char` 存储，然后：

```cpp
T* obj = new (node_storage) T(args...);
reinterpret_cast<Node*>(obj)->next = free_head_;
```

但从头到尾没有在整块存储上构造一个完整的 `Node` 对象。

代码依赖 `T` 位于 Node 起始地址这一常见布局事实，但从严格 C++ 对象生命周期规则看，通过未构造的 `Node*` 访问 `next` 存在未定义行为风险。

更严谨的方案包括：

```cpp
struct Slot {
  union {
    T object;
    Slot* next;
  };
};
```

或者分别维护对象存储数组和下标 free list。面试中如果被问“这段代码是否完全符合标准”，不能直接回答“完全没有问题”。

## 6. `FOR_EACH` 的作用

`FOR_EACH` 定义在 `for_each.h`：

```cpp
#define FOR_EACH(i, begin, end)           \
  for (auto i = (true ? (begin) : (end)); \
       apollo::cyber::base::LessThan(i, (end)); ++i)
```

它展开后仍然是一个普通 `for` 循环。

```cpp
FOR_EACH(i, 0, 10) {
  Use(i);
}
```

等价结构：

```cpp
for (auto i = 0; LessThan(i, 10); ++i) {
  Use(i);
}
```

### `(true ? begin : end)` 的作用

条件表达式始终选择 `begin`，所以运行时只求值 `begin`。

```cpp
auto i = (true ? (begin) : (end));
```

它的主要作用是让 C++ 推导出 `begin` 和 `end` 的公共类型。

例如：

```cpp
int begin = 0;
std::size_t end = 10;
```

条件表达式会得到两者协商后的公共类型，因此 `i` 不会只按 `int` 初始化。

这可以避免一部分有符号和无符号类型比较问题。

但 `end` 仍会在每次循环条件判断时重新求值。因此不要把带副作用的表达式作为 `end`：

```cpp
FOR_EACH(i, 0, NextValue()) {
  // NextValue() 可能在每次条件判断时被调用
}
```

### `LessThan` 为什么有两套实现

源码先用：

```cpp
DEFINE_TYPE_TRAIT(HasLess, operator<)
```

检测类型是否具有可取地址的成员 `operator<`。

然后：

```cpp
template <class Value, class End>
LessThan(const Value& value, const End& end) {
  return value < end;  // 两者都检测到成员 operator<
}
```

否则：

```cpp
template <class Value, class End>
LessThan(const Value& value, const End& end) {
  return value != end;
}
```

设计意图：

- 对自定义可比较类型使用 `<`。
- 对迭代器或没有成员 `<` 的类型使用 `!=`。

注意：内建整数表达式中的 `<` 不是成员运算符，因此 `HasLess<int>` 通常为 false，`FOR_EACH` 对整数实际使用 `!=` 和 `++`。

### `FOR_EACH` 的局限

- `++i` 必须是合法操作。
- 如果类型没有 `<`，必须能通过 `!=` 到达终止条件。
- `end` 在每轮循环条件中重新求值。
- 宏参数名可能和外部标识符冲突。
- 现代 C++ 通常直接用 range-for、`std::iota` 或普通 `for`。

它的优点是代码短，能统一处理整数计数器和支持 `++/!=` 的迭代器。

## 7. `ObjectPool<T>` 的构造流程

`ObjectPool` 是非线程安全版本。

### 构造

```cpp
auto pool = std::make_shared<ObjectPool<T>>(capacity, args...);
```

内部步骤：

```text
1. calloc 分配 capacity 个 Node 大小的连续存储
2. 对每个槽位执行 placement new
3. 将每个节点插入 free_head_
```

构造完成后：

- 所有 `T` 对象生命周期已经开始。
- 所有节点都在 free list 中。
- 池可以借出对象。

第二个构造函数额外接收初始化函数：

```cpp
ObjectPool(capacity, init_function, args...);
```

它先 placement new，再调用 `init_function(obj)`，最后把节点加入 free list。

### 析构

```text
1. 对所有节点显式调用 T::~T()
2. free 整个 arena
```

不能只 `free` 不析构，否则 `std::string`、`std::vector` 等非平凡对象持有的资源会泄漏。

### 构造异常问题

原版构造循环中，如果第 `k` 个 `T` 构造抛异常：

- 前 `k-1` 个对象已经构造。
- arena 已经分配。
- 构造函数抛出后 `~ObjectPool()` 不会执行。

可能造成已构造对象未析构和 arena 泄漏。强实现应记录已构造数量，在 catch 中逆序析构并 free。

## 8. `shared_ptr<T>` 如何自动归还对象

`ObjectPool::GetObject()`：

```cpp
auto self = this->shared_from_this();

return std::shared_ptr<T>(
    object,
    [self](T* object) {
      self->ReleaseObject(object);
    });
```

这里有两层所有权：

1. `shared_ptr<T>` 拥有当前借出的对象的“使用权”。
2. 删除器捕获的 `shared_ptr<ObjectPool<T>>` 保证池在删除器执行前仍然存活。

最后一个 `shared_ptr<T>` 引用销毁时：

```text
调用自定义删除器
  -> ReleaseObject(object)
  -> 节点重新加入 free list
```

删除器执行完后，捕获的 `self` 才析构，池的引用计数相应减少。

### 为什么捕获 `self` 而不是裸 `this`

调用者可能先释放外部的 pool 指针：

```cpp
std::shared_ptr<T> object;
{
  auto pool = std::make_shared<ObjectPool<T>>(1);
  object = pool->GetObject();
}

object->Use();
```

如果删除器只捕获裸 `this`，代码块结束后池已经销毁，`object` 最后销毁时会访问悬空池。

捕获 `self` 后，借出的对象持有池的强引用，池会一直活到对象归还。

### 为什么必须由 `shared_ptr` 管理 ObjectPool

`shared_from_this()` 要求对象已经被某个 `shared_ptr` 拥有。

正确：

```cpp
auto pool = std::make_shared<ObjectPool<T>>(capacity);
```

错误：

```cpp
ObjectPool<T> pool(capacity);
auto object = pool.GetObject();  // shared_from_this 抛 bad_weak_ptr
```

## 9. `ObjectPool::GetObject()` 的 free-list 操作

简化逻辑：

```cpp
if (free_head_ == nullptr) {
  return nullptr;
}

T* object = reinterpret_cast<T*>(free_head_);

auto self = shared_from_this();
std::shared_ptr<T> result(
    object,
    [self](T* ptr) {
      self->ReleaseObject(ptr);
    });

free_head_ = free_head_->next;
return result;
```

归还：

```cpp
reinterpret_cast<Node*>(object)->next = free_head_;
free_head_ = reinterpret_cast<Node*>(object);
```

### 临时 `shared_ptr` 会立即归还

```cpp
pool->GetObject()->value = 10;
```

这个表达式结束时，临时 `shared_ptr` 已经销毁，对象立即归还池中。

如果需要持续占用，必须保存：

```cpp
auto object = pool->GetObject();
object->value = 10;
```

这是读对象池测试代码时必须注意的行为。

## 10. `ObjectPool` 的状态复用

`ObjectPool` 在创建时只构造一次对象。

对象归还后不会自动恢复初始状态。例如：

```cpp
auto object = pool->GetObject();
object->value = 100;
object.reset();

auto reused = pool->GetObject();
// reused->value 通常仍是 100
```

因此调用方必须约定：

- 每次借出后手动重置。
- 提供 reset 回调。
- 使用 `CCObjectPool::ConstructObject` 在借出时重新构造。

不能把“归还”误认为“恢复默认状态”。

## 11. `ObjectPool` 不是线程安全的

以下操作都缺少同步：

```cpp
free_head_ = free_head_->next;
```

```cpp
node->next = free_head_;
free_head_ = node;
```

多个线程同时借出或归还，会发生：

- 同一对象被借给多个线程。
- free-list 节点丢失。
- free-list 成环。
- 重复归还。
- 数据竞争。

如果需要并发，必须改用 `CCObjectPool`，或在外部对 `ObjectPool` 加锁。

## 12. `CCObjectPool<T>` 的设计目标

`CCObjectPool` 在固定 arena 上实现并发借出和归还。

它把 free-list 头定义成：

```cpp
struct alignas(2 * sizeof(Node*)) Head {
  uintptr_t count;
  Node* node;
};

std::atomic<Head> free_head_;
```

`Head` 同时保存：

- 当前 free-list 头节点。
- 一个操作计数。

计数的作用是区分“指针相同但链表状态已经变化”的情况，即 ABA。

## 13. 为什么裸指针 CAS 会有 ABA

假设 free list 初始为：

```text
A -> B -> nullptr
```

只使用 `Node*` 时，可能出现：

```text
线程 T1：
  读到 head = A
  暂停

线程 T2：
  pop A，head = B
  pop B，head = nullptr
  push A，head = A

线程 T1：
  执行 CAS(expected=A, desired=B)
  CAS 成功
```

T1 以为自己仍处于原来的 `A -> B` 状态，但当前链表中 B 可能已经被借出，甚至正在被另一个对象使用。

CAS 只看到“地址又是 A”，无法看到中间发生过 pop/push。

## 14. tagged Head 如何缓解 ABA

每次修改 Head 时，`count + 1`：

```cpp
new_head.node = old_head.node->next;
new_head.count = old_head.count + 1;
```

即使节点地址重新变回 A，count 也已经不同。

T1 的 expected 是：

```text
{count = 0, node = A}
```

恢复后的 A 可能是：

```text
{count = 4, node = A}
```

整对值不相等，因此 T1 的 CAS 失败。

### tagged count 的边界

- count 最终仍会整数回绕，但 64 位下实际很难达到。
- `std::atomic<Head>` 不一定 lock-free。
- 16 字节原子可能需要库内部锁。
- 不能只看代码使用了 CAS 就断言算法在目标平台严格 lock-free。

生产代码应检查：

```cpp
free_head_.is_lock_free()
```

或者根据目标平台确认支撑库行为。

## 15. `CCObjectPool::FindFreeHead`

```cpp
Head old_head = free_head_.load(...);

do {
  if (old_head.node == nullptr) {
    return false;
  }

  new_head.node = old_head.node->next;
  new_head.count = old_head.count + 1;
} while (!free_head_.compare_exchange_weak(
    old_head, new_head,
    success_order,
    failure_order));
```

语义：

1. 读取当前 Head。
2. 队列空则返回 false。
3. 计算新的头节点和 count。
4. CAS 成功表示当前线程取走 old_head.node。
5. CAS 失败则 old_head 被更新为最新值，继续重试。

成功后，输出参数 `head` 保存被取走的旧 Head。

## 16. `CCObjectPool::ReleaseObject`

```cpp
Node* node = reinterpret_cast<Node*>(object);
Head old_head = free_head_.load(...);

do {
  node->next = old_head.node;
  new_head.node = node;
  new_head.count = old_head.count + 1;
} while (!free_head_.compare_exchange_weak(...));
```

归还步骤：

1. 当前节点的 `next` 指向旧头。
2. 新头指向当前节点。
3. CAS 发布。

并发下每个节点必须只归还一次。

重复归还同一节点会导致：

- free list 成环。
- 同一节点被借给多个所有者。
- GetObject/ConstructObject 永不结束或无限返回同一对象。

`ReleaseObject` 是 public 接口， misuse 风险较高。生产中更安全的做法是隐藏它，只允许删除器调用。

## 17. `ConstructObject` 与 `GetObject`

`CCObjectPool` 有两种使用方式。

### `ConstructAll` + `GetObject`

先构造全部对象：

```cpp
pool->ConstructAll(args...);
auto object = pool->GetObject();
```

特点：

- 所有 `T` 在 `ConstructAll` 时开始生命周期。
- `GetObject` 只借出已有对象。
- 对象状态在归还后保留。

### `ConstructObject`

```cpp
auto object = pool->ConstructObject(args...);
```

流程：

1. 从 free list 取得节点。
2. placement new 构造新的 `T`。
3. 返回 `shared_ptr<T>`。
4. 最后引用销毁时析构 `T`，再归还节点。

删除器：

```cpp
[self](T* object) {
  object->~T();
  self->ReleaseObject(object);
}
```

特点：

- 每次借出都得到新构造状态。
- 构造和析构成本在借出/归还路径。
- `ConstructObject` 与 `ConstructAll/GetObject` 不应混用。

如果先 `ConstructAll`，再对同一节点 `ConstructObject`，会在一块已经有活动 `T` 的存储上再次 placement new，没有先析构旧对象，属于错误。

## 18. `ConstructObject` 的异常安全漏洞

原版顺序：

```cpp
FindFreeHead(&free_head);       // 节点已从 free list 删除

T* ptr = new (free_head.node) T(args...); // 可能抛异常
```

如果 T 构造抛异常：

- 节点已经不在 free list。
- 没有返回给池。
- 程序之后永久少一个节点。

修复方式：

```cpp
try {
  T* ptr = new (node) T(args...);
  return MakeShared(ptr);
} catch (...) {
  ReleaseObject(reinterpret_cast<T*>(node));
  throw;
}
```

## 19. `CCObjectPool` 的析构漏洞

原版析构函数只有：

```cpp
std::free(node_arena_);
```

对于 `ConstructObject` 借出的对象，删除器会负责析构；删除器捕获 pool 的 `shared_ptr`，因此对象未归还前池不会销毁。

但对于：

```cpp
pool->ConstructAll();
```

预构造的所有对象没有对应的析构调用。若 T 是非平凡类型，直接 free arena 会跳过析构。

修复需要记录对象是否已经构造：

```text
ConstructAll 标记全部为 constructed
ConstructAll 的对象在池析构时逐个析构
ConstructObject 借出的对象在删除器析构
```

实现时必须避免同一对象被析构两次。

## 20. 零容量边界

`CCObjectPool` 构造中：

```cpp
FOR_EACH(i, 0, capacity_ - 1)
```

当 `capacity_ == 0` 时，`capacity_ - 1` 对 `uint32_t` 下溢为很大的数，随后还会访问：

```cpp
node_arena_[capacity_ - 1]
```

这是严重边界错误。

生产实现应在入口拒绝零容量，或单独定义零容量对象池的行为。

## 21. `size()` 缺失

`CCObjectPool` 声明了：

```cpp
uint32_t size() const;
```

但头文件没有给出定义，仓库里也没有找到对应实现。

直接调用会导致链接错误。

这类“声明但未实现”的接口在面试复盘中也应指出。

## 22. 对齐问题

arena 虽然通过 `sizeof(Node)` 划分槽位，但分配起点必须满足 `alignof(Node)`。

普通 `calloc` 只保证基础对齐。超对齐 T 需要：

```cpp
std::aligned_alloc
posix_memalign
operator new(size, std::align_val_t)
```

此外，Node 的 `next` 位于 T 之后，需要确认 `sizeof(Node)` 不会破坏后续节点的 T 对齐。

## 23. 内存序分析

`CCObjectPool` 使用：

- Head load：acquire。
- 成功 CAS：acq_rel。
- 失败 CAS：acquire。

目的：

- 节点被借出前，确保看到前一个线程归还时写入的 `next`。
- CAS 发布新 Head 时，确保节点状态和 next 修改对其他线程可见。

这不代表 T 对象内部自动线程安全。池只保证不同所有者取得不同节点；同一个 T 的并发访问仍需业务同步。

## 24. `shared_ptr` 的开销

```cpp
std::shared_ptr<T>(ptr, deleter)
```

需要控制块。控制块保存：

- 强引用计数。
- 弱引用计数。
- 删除器。
- 删除器捕获的 pool `shared_ptr`。

因此每次借出可能产生：

- 控制块分配。
- 原子引用计数操作。

如果对象池本来就是为了降低分配开销，`shared_ptr` 控制块自身的分配可能削弱收益。

可能的优化：

- `std::allocate_shared`。
- 池内部管理控制块。
- `intrusive_ptr`。
- 借用期间使用 `unique_ptr`，池生命周期由外部严格管理。

## 25. ObjectPool 与 CCObjectPool 对比

| 维度 | ObjectPool | CCObjectPool |
| --- | --- | --- |
| 线程安全 | 否 | free list 并发安全 |
| 构造时机 | 池构造时全部构造 | `ConstructObject` 时构造 |
| free list | 普通 `Node*` | tagged atomic Head |
| ABA | 不涉及并发 | count 缓解 ABA |
| 对象状态 | 归还后保留 | `ConstructObject` 每次重建 |
| 容量 | 固定 | 固定 |
| 空池 | `nullptr` | `nullptr` |
| 主要风险 | 数据竞争、状态污染 | 构造异常、析构、double release |

## 26. 什么时候使用对象池

适合：

- 对象类型固定。
- 分配非常频繁。
- 峰值数量可预测。
- 单对象构造和析构成本可控。
- 可以接受固定容量和耗尽失败。
- 能够定义状态重置协议。

不适合：

- 对象数量持续增长且无上界。
- 对象很大且长期占用。
- 对象类型频繁不同。
- 生命周期由外部复杂代码控制。
- 通用容器或通用分配需求。

直接 `make_shared/new` 更合适的场景：

- 分配频率低。
- 数量没有明确上界。
- 更看重通用性和代码简单性。
- 不想承担池容量、归还和状态管理复杂度。

## 27. 面试标准问答

### 为什么使用对象池？

通过预分配固定 arena 和 free list，减少高频动态分配、分配器锁竞争和碎片，并让对象地址稳定、访问更集中。代价是固定容量、对象状态管理和生命周期协议更复杂。

### placement new 的作用是什么？

在已经分配的原始存储上构造对象，启动对象生命周期。它不分配内存。对象结束使用时必须显式析构。

### `GetObject` 为什么返回 `shared_ptr`？

用引用计数表达借用期。最后一个引用销毁时，自定义删除器自动把节点归还 free list，避免手动归还遗漏。

### 删除器为什么捕获 pool 的 `shared_ptr`？

保证借出的对象仍存活时，对象池不会被销毁。如果只捕获裸 `this`，外部释放 pool 后对象归还时会访问悬空池。

### 为什么必须用 `make_shared` 创建池？

`enable_shared_from_this::shared_from_this()` 要求对象已有 shared ownership。栈对象或 unique_ptr 拥有的池调用它会抛 `bad_weak_ptr`。

### `ObjectPool` 为什么不是线程安全的？

`free_head_` 是普通指针，借出和归还都执行非原子的读改写。多个线程会竞争同一头指针，导致重复借出或链表损坏。

### `CCObjectPool` 如何支持并发？

使用 `std::atomic<Head>`。借出和归还都通过 CAS 修改头节点，失败后重新读取并重试。

### tagged count 为什么能缓解 ABA？

CAS 比较整个 `(count, node)`。即使 node 地址重新回到原值，操作计数已经变化，旧 CAS 会失败。

### `CCObjectPool` 是否保证 lock-free？

不保证。代码是 lock-free 算法，但 `std::atomic<Head>` 可能不是无锁实现，取决于平台和 Head 大小，应检查 `is_lock_free()`。

### `GetObject` 与 `ConstructObject` 的区别？

`GetObject` 借出已经构造的对象，归还后保留状态；`ConstructObject` 借出时 placement new，新对象具有重新构造的状态，归还时先析构。

### 原版对象池的主要生产风险？

- 构造抛异常后节点或 arena 泄漏。
- `CCObjectPool` 对 `ConstructAll` 构造的对象没有统一析构。
- double release 会破坏 free list。
- 零容量会下溢。
- 超对齐类型可能不满足对齐。
- `size()` 只有声明没有定义。
- `ObjectPool` 非线程安全。
- Node 布局依赖和严格对象模型存在风险。

### 如果让你修复，优先做什么？

1. 增加容量和对齐检查。
2. 为构造过程增加异常回滚。
3. 记录已构造对象，修正析构规则。
4. 禁止用户直接调用 ReleaseObject，只允许删除器归还。
5. 增加归属校验，检测 double release。
6. 检查 atomic Head 的 lock-free 属性。
7. 补测试：零容量、构造异常、重复归还、超额借出、超对齐、池寿命。

## 28. 一分钟回答模板

> CyberRT 的 ObjectPool 用一个连续 arena 保存固定数量 Node，每个 Node 由 T 对象和 free-list next 指针组成。构造时通过 placement new 初始化对象，并把节点串成空闲链表。GetObject 从链表头借出对象，返回一个捕获 pool shared_ptr 的自定义删除器 shared_ptr；最后一个引用销毁时自动把节点归还。ObjectPool 本身没有并发保护。CCObjectPool 使用带 count 的 atomic Head，通过 CAS 同时完成借出和归还，count 防止节点地址复用造成的 ABA。两者容量固定，空池返回 nullptr。原版仍有构造异常、析构、double release、零容量、对齐和严格对象生命周期等问题。

## 29. 最后需要记住的六个结论

1. 对象池管理的是对象生命周期，不只是内存。
2. free list 中的节点只能有一个状态：空闲或借出。
3. `shared_ptr` 删除器负责自动归还，捕获 self 负责池寿命。
4. `ObjectPool` 非线程安全；`CCObjectPool` 用 tagged CAS。
5. ABA 用 count 不能只靠裸节点指针。
6. 面试高分点不在复述代码，而在指出异常、析构、double release、对齐和 lock-free 边界。
