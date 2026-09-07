# CyberRT UnboundedQueue 无界并发队列源码讲解

本文按照 `cyber/base/unbounded_queue.h` 的源码说明实现。全文只解释源码怎样定义、怎样运行以及关键代码为什么存在，不讨论缺陷和改进方案。

## 1. 这个队列要实现什么

`UnboundedQueue<T>` 要实现以下能力：

- 多个线程可以调用 `Enqueue` 添加元素。
- 多个线程可以调用 `Dequeue` 取出元素。
- 队列不使用 `std::mutex`。
- 队列容量不预先固定。
- 每个元素通过动态分配的 `Node` 保存。
- 能查询当前元素数量。
- 能判断队列是否为空。
- 能清空并重新初始化队列。

它提供的主要接口：

```cpp
void Enqueue(const T& element);
bool Dequeue(T* element);
size_t Size();
bool Empty();
void Clear();
```

## 2. 什么是无界队列

无界队列指队列没有固定的数组容量，也不像 `BoundedQueue` 那样在初始化时分配一组固定槽位。

每次调用 `Enqueue` 时，队列创建一个新节点：

```cpp
auto node = new Node();
node->data = element;
```

因此队列能容纳的元素数量由可用内存和节点分配结果决定，而不是由固定容量决定。

“无界”表示没有源码规定的固定元素上限，不表示内存真的无限。

## 3. 什么是这里的无锁实现

源码没有使用：

```cpp
std::mutex
std::condition_variable
```

并发修改集中在三个原子变量：

```cpp
std::atomic<Node*> head_;
std::atomic<Node*> tail_;
std::atomic<size_t> size_;
```

生产者和消费者通过原子 load 和 CAS 修改 `head_`、`tail_`。

CAS 的基本含义是：

```text
只有当原子变量仍等于 expected 时，
才把它改成 desired。
```

如果 CAS 失败，说明其他线程先修改了该变量，当前线程根据最新值继续尝试。

## 4. 总体结构

类模板的核心结构：

```cpp
template <typename T>
class UnboundedQueue {
 public:
  UnboundedQueue();
  ~UnboundedQueue();

  void Clear();
  void Enqueue(const T& element);
  bool Dequeue(T* element);
  size_t Size();
  bool Empty();

 private:
  struct Node;
  void Reset();
  void Destroy();

  std::atomic<Node*> head_;
  std::atomic<Node*> tail_;
  std::atomic<size_t> size_;
};
```

可以分为三部分：

```text
head_ / tail_
  维护链表头尾

Node
  保存 T 数据和链表关系

size_
  记录入队和出队操作产生的元素数量变化
```

## 5. Node 的结构

源码中的节点：

```cpp
struct Node {
  T data;
  std::atomic<uint32_t> ref_count;
  Node* next = nullptr;

  Node() {
    ref_count.store(2);
  }

  void release() {
    ref_count.fetch_sub(1);
    if (ref_count.load() == 0) {
      delete this;
    }
  }
};
```

每个节点包含：

### `data`

保存业务元素。

### `next`

指向链表中的下一个节点。

链表方向为：

```text
head_ -> Node A -> Node B -> Node C -> nullptr
```

### `ref_count`

节点创建时计数为 2。

队列在推进 `tail_` 或 `head_` 后，会调用旧节点的 `release()`。

`release()` 将计数减 1；源码随后检查计数是否为 0，为 0 时删除节点。

## 6. 初始化状态

构造函数调用：

```cpp
Reset();
```

`Reset`：

```cpp
void Reset() {
  auto node = new Node();
  head_.store(node);
  tail_.store(node);
  size_.store(0);
}
```

初始化后：

```text
head_ ─┐
       ├─> dummy Node -> nullptr
tail_ ─┘
```

`head_` 和 `tail_` 指向同一个节点。

这个节点不保存业务数据，它的作用是让空队列和非空队列拥有相同的链表结构。

第一个真实元素入队后：

```text
head_ -> dummy Node -> A
                    ↑
                  tail_
```

当 A 出队后：

```text
head_ -> A -> ...
```

A 成为新的队列头节点。

因此 `head_` 指向的节点表示当前队列的头部边界；`head_->next` 才是下一个等待出队的业务元素。

## 7. 为什么需要 dummy 节点

如果没有 dummy 节点，头部节点可能同时承担：

- 队列头指针目标。
- 被消费者读取的业务元素。
- 出队后需要修改的指针。

有了 dummy 节点后，源码统一使用：

```cpp
head_next = old_head->next;
```

判断是否有业务元素。

空队列条件固定为：

```cpp
head_->next == nullptr
```

入队和出队始终围绕“当前头节点的 next”运行，不需要单独维护头节点的前驱指针。

## 8. Enqueue 的整体流程

源码：

```cpp
void Enqueue(const T& element) {
  auto node = new Node();
  node->data = element;

  Node* old_tail = tail_.load();

  while (true) {
    if (tail_.compare_exchange_strong(old_tail, node)) {
      old_tail->next = node;
      old_tail->release();
      size_.fetch_add(1);
      break;
    }
  }
}
```

可以拆成五步：

```text
1. 创建新节点
2. 复制业务数据
3. 读取当前尾部
4. CAS 把 tail_ 改为新节点
5. 连接旧尾部，并更新引用计数和 size
```

## 9. Enqueue 的并发执行

假设队列当前为：

```text
head_ -> dummy -> A
                 ↑
               tail_
```

线程 P1 和 P2 同时入队 B、C。

初始都读取：

```text
old_tail = A
```

P1 先执行：

```text
tail_.CAS(A, B) 成功
```

队列尾部状态变为：

```text
tail_ = B
A->next 尚未赋值
```

P2 的 CAS：

```text
tail_.CAS(A, C)
```

失败，因为 `tail_` 已经是 B。

`old_tail` 被更新为 B，随后 P2 重试：

```text
tail_.CAS(B, C) 成功
```

两个生产者不会同时把 `tail_` 改成自己的节点。

## 10. Enqueue 中 `old_tail->release()` 的含义

一个节点被新节点取代为 tail 后，旧 tail 不再承担当前 tail 位置。

源码调用：

```cpp
old_tail->release();
```

减少旧 tail 的引用计数。

Node 初始 `ref_count = 2`。队列在推进结构指针时通过 `release()` 递减计数。

当计数变为 0 时，`delete this` 释放该节点。

## 11. Dequeue 的整体流程

源码：

```cpp
bool Dequeue(T* element) {
  Node* old_head = head_.load();
  Node* head_next = nullptr;

  do {
    head_next = old_head->next;

    if (head_next == nullptr) {
      return false;
    }
  } while (!head_.compare_exchange_strong(old_head, head_next));

  *element = head_next->data;
  size_.fetch_sub(1);
  old_head->release();
  return true;
}
```

可以拆成六步：

```text
1. 读取当前 head
2. 读取 head->next
3. next 为空则队列为空
4. CAS 把 head 推进到 next
5. 复制 next 中的业务数据
6. 旧 head release，size 减 1
```

## 12. Dequeue 的并发执行

假设：

```text
head_ -> dummy -> A -> B
```

消费者 C1 和 C2 同时读取：

```text
old_head = dummy
head_next = A
```

C1 先执行：

```text
head_.CAS(dummy, A) 成功
```

此时 A 成为新的头节点：

```text
head_ -> A -> B
```

C2 的 CAS：

```text
head_.CAS(dummy, A)
```

失败，因为 head 已经是 A。

失败后 `old_head` 更新为 A，C2 重新读取：

```text
head_next = B
```

于是 C2 可以继续尝试取出 B。

同一个旧 head 只能由一个消费者成功推进，因此 A 不会被 C1 和 C2 同时取走。

## 13. Dequeue 后 dummy 的变化

出队前：

```text
head_ -> dummy -> A -> B
```

消费者取 A 时：

```text
old_head = dummy
head_next = A
```

CAS 成功后：

```text
head_ -> A -> B
```

随后读取：

```cpp
*element = A->data;
```

旧 dummy：

```cpp
old_head->release();
```

新的 A 节点成为下一次出队操作的头边界。

下一次出队：

```text
old_head = A
head_next = B
```

因此每次成功出队都会让原来的第一个真实元素变成新的队列头节点。

## 14. 空队列判断

空队列状态：

```text
head_ 和 tail_ 指向同一个节点
head_->next == nullptr
```

源码只检查：

```cpp
if (old_head->next == nullptr) {
  return false;
}
```

只要当前 head 节点的 next 为空，`Dequeue` 就返回 false。

`Dequeue` 返回 true 表示：

```text
成功取得一个业务元素
head_ 已经推进
size_ 已经减 1
```

返回 false 表示：

```text
本次读取时 head_->next 为空
没有修改 head_
```

## 15. size_ 如何变化

入队 CAS 和节点连接完成后：

```cpp
size_.fetch_add(1);
```

出队成功并取得数据后：

```cpp
size_.fetch_sub(1);
```

`Size()`：

```cpp
return size_.load();
```

`Empty()`：

```cpp
return size_.load() == 0;
```

因此这两个接口直接读取原子计数的当前值。

## 16. Clear 和 Destroy

`Clear()`：

```cpp
void Clear() {
  Destroy();
  Reset();
}
```

先销毁当前链表，再建立一个新的 dummy 节点。

`Destroy()`：

```cpp
void Destroy() {
  auto ite = head_.load();
  Node* tmp = nullptr;

  while (ite != nullptr) {
    tmp = ite->next;
    delete ite;
    ite = tmp;
  }
}
```

从 `head_` 开始沿 `next` 遍历链表，逐个删除节点。

析构函数：

```cpp
~UnboundedQueue() {
  Destroy();
}
```

对象生命周期结束时同样从 head 开始清理整条链表。

## 17. 与 BoundedQueue 的结构差异

| 维度 | UnboundedQueue | BoundedQueue |
| --- | --- | --- |
| 容量 | 不固定 | 固定 |
| 存储 | 动态 Node 链表 | 连续环形数组 |
| 初始化 | 创建一个 dummy Node | 分配固定槽位 |
| 入队 | 创建 Node，CAS tail | 预留 tail，写槽位，提交 commit |
| 出队 | CAS head 到 next | 检查 commit，CAS head |
| 释放 | Node release | 节点在队列析构时统一处理 |
| 等待接口 | 无 WaitEnqueue/WaitDequeue | 有 WaitEnqueue/WaitDequeue |

`BoundedQueue` 通过 `tail/commit/head` 管理固定槽位的生产和消费。

`UnboundedQueue` 通过新 Node 加入链表来扩展容量。

## 18. 面试验证应能复述的完整流程

### Enqueue

```text
new Node
  -> node.data = element
  -> 读取 tail_
  -> CAS tail_ 从 old_tail 改为 node
  -> old_tail->next = node
  -> old_tail.release()
  -> size_ + 1
```

### Dequeue

```text
读取 head_
  -> 读取 head_->next
  -> next 为空则返回 false
  -> CAS head_ 从 old_head 改为 next
  -> 复制 next->data
  -> size_ - 1
  -> old_head.release()
  -> 返回 true
```

## 19. 高频面试问答

### 为什么队列需要 dummy 节点？

`head_` 指向队列头边界，不直接指向第一个业务元素。实际业务元素从 `head_->next` 开始。这样空队列统一表现为 `head_->next == nullptr`，出队时只需把 `head_` 推进到 next。

### Enqueue 的并发控制点是什么？

`tail_.compare_exchange_strong(old_tail, node)`。成功线程把新节点设置为新的 tail，失败线程使用更新后的 old_tail 重试。

### Dequeue 的并发控制点是什么？

`head_.compare_exchange_strong(old_head, head_next)`。成功线程推进头边界，失败线程重新读取 head 和 next。

### 为什么同一个元素不会被多个消费者成功取走？

多个消费者可能读取相同的 old_head，但只有一个 CAS 能把 head 从 old_head 推进到 head_next。失败者必须使用新的 head 重试。

### 空队列怎么判断？

读取 `head_->next`。如果为空，当前没有可出队元素，`Dequeue` 返回 false。

### size_ 如何更新？

入队结构修改完成后执行 `size_.fetch_add(1)`；出队取得元素后执行 `size_.fetch_sub(1)`。

### Node 的 release 做什么？

把 `ref_count` 减 1；源码在计数变为 0 时执行 `delete this`。

### Clear 做什么？

先调用 `Destroy` 沿 head 链表删除所有节点，再调用 `Reset` 新建 dummy 节点，把 head 和 tail 都指向它，并把 size 清零。

### 和 BoundedQueue 最大区别是什么？

UnboundedQueue 使用动态链表节点，容量不固定；BoundedQueue 使用固定环形数组，并通过 tail、commit、head 和 WaitStrategy 管理固定容量与等待。

## 20. 一分钟总结

> `UnboundedQueue<T>` 使用以 dummy 节点开头的链表。初始化时 `head_` 和 `tail_` 指向同一个 dummy 节点。入队创建新 Node，通过 CAS 推进 `tail_`，再把旧 tail 的 next 连接到新节点，并减少旧 tail 的引用计数。出队读取 `head_->next`，通过 CAS 把 `head_` 推进到该节点，然后复制元素并减少旧 head 的引用计数。Node 包含 T、`next` 和初始为 2 的原子引用计数，`release()` 递减并在计数为 0 时删除节点。队列元素数量由原子 `size_` 在入队和出队成功后递增、递减。Clear 和析构通过 Destroy 沿 head 链表删除全部节点。
