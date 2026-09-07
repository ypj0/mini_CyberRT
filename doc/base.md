## 无锁哈希表

### 实现概览

当前实现位于 `base/atomic_hash_map.h`，整体结构如下：

- 固定大小桶数组 `Bucket table_[TableSize]`，不支持扩容。
- `TableSize` 必须是 2 的幂，桶下标通过 `key & (TableSize - 1)` 计算。
- 每个桶是一条按 `key` 升序排列的单链表。
- 桶头使用哨兵 `head_`，哨兵不保存业务数据。
- 节点通过 `next` 原子指针发布，已有节点在 Map 析构前不会被单独删除。
- 已存在 key 的 value 通过 `std::atomic<V*>` 原子替换。
- 插入和更新使用 CAS 失败重试，不使用 `std::mutex`。

因此它更准确的定位是：**固定容量、分桶、基于原子指针和 CAS 的并发哈希表**。算法代码中没有显式互斥锁，但“没有 `std::mutex`”并不自动等于“所有操作严格满足 C++ 意义上的 lock-free”。

### 三个最容易答错的点

1. **“固定桶数”不等于“固定元素数”**

   桶数组大小固定，但每个桶可以继续挂新节点。`TableSize = 8` 时仍然可以保存 100 个 key，只是平均链长会增加。

2. **“读取没有 CAS 重试”不等于无条件满足严格 Wait-Free**

   当前 `Get/Has` 的代码路径只向前遍历一次，不会像插入那样退回去重试，这是很实用的低延迟读路径。但若并发插入使桶内链表持续增长，遍历步数并不会有独立于其他线程的固定上界，因此面试中更严谨的说法是：

   > 读操作没有写者等待、没有 CAS 循环，属于非阻塞的单遍读路径；在元素集合稳定的业务阶段，可以视为 Wait-Free 读。

3. **“原子指针替换成功”不等于“旧对象可以立即释放”**

   `std::atomic<V*>` 只保护地址。读者可能已经拿到旧地址，此时写者即使正确完成了 CAS，也还不能证明旧对象无人使用。这是 SMR（Safe Memory Reclamation，安全内存回收）问题。

### 核心结构与面试图解

#### 1. 三层结构：Bucket、Entry、V

```text
AtomicHashMap
  table_[TableSize]
        |
        v
      Bucket
        |
        v
  head_ -> Entry(key, next, value_ptr) -> Entry -> ...
                        |
                        v
                        V
```

要区分三种“指针关系”：

- `next` 连接 `Entry` 节点，决定链表结构。
- `value_ptr` 从 `Entry` 指向实际的 `V`。
- `Get(K, V**)` 返回的是 `value_ptr` 指向的地址；调用方得到的是 `V*`。

`std::atomic` 只让 `next` 和 `value_ptr` 的地址操作原子，不会自动让 `V` 的整个对象变成原子对象，也不会延长 `V` 的生命周期。

#### 2. 固定桶数可以容纳超过桶数的元素

设 `TableSize = 8`，则 `mode_num_ = 7`：

| key | 二进制低 3 位 | `key & 7` | 桶 |
| --- | --- | ---: | --- |
| 1 | 001 | 1 | 1 |
| 9 | 1001 | 1 | 1 |
| 17 | 10001 | 1 | 1 |

所以 `1`、`9`、`17` 都进入桶 1；8 个桶并不表示最多只能存 8 个元素。

若依次插入 `1`、`17`、`9`，桶内最终仍按键有序排列：

```text
head -> Entry(1) -> Entry(9) -> Entry(17) -> nullptr
```

这就是“链地址法 + 有序链表”的核心。

#### 3. `Find` 为什么同时返回前驱和插入点

已有链表 `1 -> 9 -> 17`，查找不存在的 `5`：

```text
prev = Entry(1)
target = Entry(9)   // target->key > 5
return false
```

此时新节点直接准备为：

```text
Entry(5) -> target(9)
```

再用 CAS 把：

```text
1 -> 9
```

改为：

```text
1 -> 5 -> 9
```

`prev` 的意义是“要修改哪条 next 链接”，`target` 的意义是“CAS 的 expected 值”和“新节点的后继”。这也是面试中解释 `Find(Entry**, Entry**)` 最关键的地方。

#### 4. 两种 `Get` 的指针层级

假设 `V = std::string`：

```cpp
std::string* pointer = nullptr;
map.Get(9, &pointer);  // 参数类型：std::string**
// pointer 指向 map 内部的 string，非拥有指针

std::string copy;
map.Get(9, &copy);     // 参数类型：std::string*
// map 把内部 string 复制到 copy
```

`Get(K, V*)` 复制返回并不意味着内部实现天然安全。它仍会先读取内部 `V*`，再执行 `*value = *val`；这两步之间依然存在 SMR 窗口。

### 高频面试题与八股

#### 1. 为什么叫无锁哈希表？它真的完全 lock-free 吗？

回答重点：

- `Has`、`Get` 使用原子 load，插入和更新使用 CAS 重试，没有业务层互斥锁。
- 插入的线性化点是 `prev->next` 成功 CAS；新 value 的线性化点是 `value_ptr` 成功 CAS。
- CAS 失败说明其他线程先完成了操作，当前线程重新查找并重试。
- 严格来说，`new`/`delete` 背后的通用内存分配器可能加锁，因此端到端操作不一定 lock-free。
- 若要严格保证 lock-free，可以预分配节点、使用无锁对象池或受控内存池，并确保目标平台上的原子指针 CAS 本身是 lock-free。

八股区分：

- **non-blocking**：某个线程暂停不会让其他所有线程永远无法推进。
- **lock-free**：系统整体始终至少有一个线程能取得进展。
- **wait-free**：每个线程都能在有限步骤内完成。
- **obstruction-free**：只有没有竞争时才能保证单个线程完成。

CAS 重试循环通常只能提供 lock-free 进展；某个线程可能因竞争持续失败而饥饿。

进一步追问“这个 Map 的读操作是不是 Wait-Free”时，建议回答：

- 从代码路径看，`Get/Has` 没有任何 CAS 重试或锁等待。
- 从严格理论定义看，遍历长度仍取决于桶内节点数。
- 如果业务阶段保证节点集合稳定，读路径可视为 Wait-Free。
- 如果允许无界并发插入，链长可能受写者影响，谨慎表述为“无重试、非阻塞读路径”更准确。

#### 2. 为什么桶数量必须是 2 的幂？

因为：

```cpp
index = key & (TableSize - 1);
```

只有在 `TableSize` 是 2 的幂时，这个掩码才等于 `key % TableSize`，并且每个桶都可能被均匀访问。

例如：

```cpp
TableSize = 8;
mode_num_ = 7;  // 二进制 111
key & 7         // 保留 key 的低 3 位
```

若 `TableSize = 7`，直接使用 `key & 6` 无法替代取模，桶分布也不正确。

`ValidAtomicHashMapKey` 同时约束：

- `K` 必须是整数类型。
- `TableSize` 必须非零且只有一个二进制 1，即 2 的幂。

#### 3. 有符号整数 key 会不会导致桶下标越界？

不会。

表达式中的 `mode_num_` 是 `uint64_t`，进行按位与运算前，整数 key 会按 C++ 整型转换规则转换为无符号值。最终结果的低 `log2(TableSize)` 位一定小于 `TableSize`，因此不会越界。

但负数和正数可能落入相同的桶，这是正常的哈希冲突。

#### 4. 当前哈希函数有什么问题？

当前直接使用 key 的低位作为桶下标：

```cpp
key & (TableSize - 1)
```

优点：

- 计算极快。
- 对连续整数 key 分布良好。
- 不需要额外调用 `std::hash`。

缺点：

- 如果业务 key 大量只差 `TableSize` 的整数倍，会全部落入同一个桶。
- 如果 key 的低位有明显规律，冲突率会很高。
- 它没有做高位混洗，不具备通用哈希函数的质量保证。

工业实现通常先用乘法哈希、Fibonacci hashing、splitmix64 等方式混合高低位，再用掩码选桶。

#### 5. 为什么使用链地址法，而不是开放寻址？

链地址法的节点通过一次原子 CAS 即可发布，适合并发插入和稳定节点地址。

开放寻址通常需要：

- 并发探测空槽。
- 删除时使用 tombstone。
- 扩容时迁移全部元素。
- 避免多个生产者同时写入同一槽。

这些操作的并发线性化和 ABA 处理更复杂。

当前实现选择“固定容量 + 链地址法”，明显是为了简化并发发布和查找。

#### 6. 为什么每个桶需要哨兵节点？

哨兵让空桶和非空桶拥有相同结构，插入时总能找到前驱节点：

```text
head_ -> first -> second -> nullptr
```

没有哨兵时，插入链表头需要单独修改桶头指针，并处理空桶特判。哨兵可以统一成修改 `prev->next`。

当前桶头使用 `std::unique_ptr<Entry>`，因为各线程只通过 `next` 原子指针遍历，不需要替换桶头地址。

#### 7. `Entry` 中哪些字段为什么是原子的？

`next` 必须是 `std::atomic<Entry*>`：

- 多个写线程可能同时尝试修改同一个前驱的 `next`。
- 读线程也可能同时遍历链表。
- 普通指针读写发生数据竞争属于未定义行为。

`value_ptr` 是 `std::atomic<V*>`：

- 更新已存在的 key 时，节点和链表结构不变，只替换 value 指针。
- 多个写线程通过 CAS 竞争替换 value。

`key` 在节点发布后不再修改，因此不需要原子类型。

#### 8. 插入一个新 key 的完整流程是什么？

1. `Find` 查找 key。
2. 若不存在，返回前驱 `prev` 和第一个大于 key 的节点 `target`。
3. 创建 `new_entry`，设置 `new_entry->next = target`。
4. 对 `prev->next` 执行：

```cpp
compare_exchange_strong(target, new_entry);
```

5. 成功表示新节点完成发布。
6. 失败表示 `prev->next` 已被其他线程修改，需要重新 `Find`。

这里不能使用普通赋值：

```cpp
prev->next = new_entry;
```

因为两个线程可能同时插入，后写会覆盖先写结果，造成节点丢失。

#### 9. CAS 失败后为什么必须重新 `Find`？

失败可能来自：

- 其他线程插入了相同 key。
- 其他线程在同一位置插入了另一个 key。
- 目标节点不在 `prev->next` 的位置了。

失败时 `expected` 会被更新为原子变量的当前值，但由于前面还可能发生更多并发变化，不能只沿着新值继续，应重新执行完整查找。

#### 10. 两个线程同时插入相同 key 会发生什么？

两个线程都可能先判断 key 不存在。

第一个线程 CAS 成功后，第二个线程 CAS 失败。第二个线程重新 `Find` 时会发现 key 已存在，于是转走“更新 value”的分支。

因此当前 `Set` 是 **upsert** 语义：

- key 不存在：插入。
- key 已存在：替换 value。

若产品需要“仅插入”，应增加 `InsertIfAbsent`，并在发现 key 已存在时回收新节点并返回失败。

#### 11. 为什么成功 CAS 后可以直接使用 `new_entry`？

在发布之前，`new_entry` 只被当前线程持有：

```cpp
new_entry->next.store(target, std::memory_order_release);
```

成功 CAS 后，它才可能被其他线程通过 `next` 发现。发布后不再修改节点的 `key` 或 `next`，因此其他线程可以安全读取其结构。

#### 12. 为什么 `next.store` 使用 release？

节点创建过程中还存在对 `key`、`value_ptr` 等字段的写入。release store 保证：

- 当前线程在 store 之前完成的写入。
- 在其他线程 acquire load 到该指针后都可见。

只使用 relaxed store 可能导致其他线程先看到节点指针，却看不到完整初始化内容。

#### 13. 为什么遍历 `next` 使用 acquire？

acquire load 与发布该节点的 release store/CAS 形成 synchronizes-with 关系。

这保证读到 `next` 后：

- 节点已经完成构造。
- `key` 已经初始化。
- `value_ptr` 的初始值已经可见。

所以释放/获取配对是“安全发布对象”的常见模式。

#### 14. 为什么 CAS 使用 `memory_order_acq_rel`？

成功的 CAS 同时承担两种作用：

- acquire：观察此前线程发布的节点或 value。
- release：把当前线程完成的新节点或新 value 发布给后续线程。

失败路径只使用 `memory_order_relaxed`，因为失败时没有新数据需要发布，后续通常会重新查找或重新加载。

#### 15. 为什么 `compare_exchange_strong` 的 expected 参数必须以引用传入？

因为 CAS 失败时需要把原子变量的当前值写回 expected。

例如：

```cpp
Entry* expected = target;
prev->next.compare_exchange_strong(expected, new_entry);
```

失败后 `expected` 会变成 `prev->next` 的最新值。

需要注意的是，当前代码中的 `target` 在 CAS 失败后也会被修改，但下一轮 `Find` 会重新给它赋值，所以不会继续使用旧的语义。

#### 16. 应该使用 `compare_exchange_weak` 还是 `compare_exchange_strong`？

- `compare_exchange_weak` 允许伪失败，通常适合外层本来就有重试循环的场景。
- `compare_exchange_strong` 不会伪失败，但某些平台实现可能更昂贵。

插入和 value 更新外都有 `while (true)` 重试，因此通常可以使用 weak。当前选择 strong 更直观，但不是唯一正确写法。

#### 17. 当前实现存在 ABA 问题吗？

对链表结构而言，当前没有 `Erase`，节点在 Map 析构前不会释放或重新插入，因此经典的“节点被删除后地址复用”的 ABA 风险暂时不明显。

但未来若增加 Erase，例如：

1. CAS 读取 `prev->next == A`。
2. 其他线程删除 A。
3. 分配器把同一地址重新分配给另一个节点。
4. 该地址再次被插回 `prev->next`。
5. 原线程的 CAS 可能错误成功。

此时需要：

- tagged pointer/versioned pointer。
- 延迟回收。
- hazard pointer。
- RCU 或 epoch 回收。

#### 18. `std::atomic<V*>` 是否能保证 V 的线程安全？

不能。

它只保证指针变量的 load/store/CAS 是原子的，不保证：

- `V` 对象的构造和析构线程安全。
- 一个线程持有的裸指针在另一个线程删除对象后仍然有效。
- 对 `*V` 的并发读写安全。

这是当前实现最关键的并发缺陷。

#### 19. 当前 `Get` 与 `Set` 并发为什么会产生 use-after-free？

可能交错如下：

```text
Get 线程：读取 value_ptr，得到旧值指针 old
Set 线程：CAS(value_ptr, old, new) 成功
Set 线程：delete old
Get 线程：*value = *old       // 访问已经释放的对象
```

`Get(K, V*)` 虽然返回的是值的副本，但它仍然要先把内部指针加载出来，再解引用复制。加载和解引用之间没有生命周期保护，所以同样存在竞态。

当前头文件中已经用 `@warning` 明确说明了这一限制。

#### 20. 上游 CyberRT 为什么看起来没有处理这个问题？

上游实现与此处语义基本一致，其并发测试只让多个线程并发调用 `Set`，等所有写线程 `join` 后才调用 `Get`。

它覆盖的是：

- 并发插入。
- 并发更新同一个 key。
- 写完成后读取。

它没有覆盖：

- 一个线程持续 `Get`。
- 另一个线程同时 `Set` 更新同一个 key。

测试没有覆盖，不等于交错一定安全。并发代码的正确性不能仅由“上游项目也这样写”推导。

#### 21. 如何修复 value 生命周期问题？

方案一：读写锁。

- `Get` 获取读锁。
- `Set` 更新和删除旧值获取写锁。
- 最简单、最稳妥，但不再是纯无锁实现。

方案二：RCU/hazard pointer/epoch。

- 读者声明自己正在使用某个地址。
- 写者延迟回收旧值，直到确认没有读者持有它。
- 适合读多写少，但实现复杂。

方案三：引用计数所有权。

- value 使用引用计数对象。
- 读者先获得一份所有权再访问。
- `std::atomic<std::shared_ptr<T>>` 可以提供相关能力，但性能和实现细节需要评估。

方案四：延迟回收。

- 更新时不立即删除旧值。
- 将旧值放入 retired 队列，在安全点统一回收。
- 实现比 hazard pointer 简单，但需要控制内存增长。

### SMR 专题

#### 什么是 SMR？

SMR 是 Safe Memory Reclamation，安全内存回收。

在无锁数据结构中：

- CAS 可以安全解决“谁成功修改共享指针”的问题。
- CAS 不能解决“旧对象什么时候可以释放”的问题。
- 只要还有一个读者可能持有旧地址，写者就不能证明 `delete` 安全。

SMR 的目标是建立一个“安全点”：

> 当所有可能访问旧对象的读者都离开临界区后，再回收该对象。

#### 为什么 memory order 不能代替 SMR？

release/acquire 解决的是可见性：

- 读者看到新指针后，能看到新对象完整的构造结果。

它不解决生命周期：

- 读者可能在看到新指针之前已经保存了旧指针。
- 读者可能在旧指针上继续执行复制、比较或业务访问。
- 写者的 `delete` 不会因为曾使用 acquire load 就等待这些读者结束。

因此：

```text
原子性 != 可见性 != 生命周期安全
```

三者需要分别设计。

#### 常见 SMR 技术对比

| 技术 | 基本思路 | 优点 | 代价 |
| --- | --- | --- | --- |
| 读写锁 | 读者持读锁，写者持写锁 | 简单、正确性容易保证 | 有阻塞和竞争成本 |
| RCU | 读者进入宽限期，写者延迟回收 | 读路径极轻 | 实现和内存模型复杂 |
| Hazard Pointer | 读者登记正在使用的地址 | 回收及时、无需阻塞读者 | 需要维护 hazard 槽位 |
| Epoch Reclamation | 按全局 epoch 分批回收 | 读开销较低、适合批量场景 | 需要安全点和 epoch 管理 |
| 引用计数 | 读者先取得所有权 | 生命周期清晰 | 原子引用计数有性能成本 |
| 永不立即删除 | 旧值留到 Map 析构 | 实现最简单 | 长期运行内存增长 |

Java 等托管运行时通常可以依赖 GC 延迟回收；C++ 没有自动 GC，所以需要显式选择上述方案之一。

#### 面试时如何评价“上游就是这样写的”？

不要简单回答“上游也这样，所以没问题”，也不要把原实现完全否定。更成熟的回答是：

1. 原实现的结构设计、CAS 插入和内存发布逻辑是成立的。
2. 原实现的并发测试主要覆盖并发写、写后读，没有覆盖同 key 的并发 `Get/Set`。
3. 如果业务保证注册完成后只读，或者外部锁覆盖整个读取期，当前设计可以按约定使用。
4. 如果承诺任意线程可以在任意时刻读取并更新同一个 key，就必须引入 SMR。
5. 工程上应先确认调用模型，再决定是加锁、RCU、hazard pointer 还是延迟回收，而不是只做局部 `delete` 修补。

#### 22. 为什么不能直接把 `std::unordered_map` 用原子操作包起来？

因为 `std::unordered_map`：

- 普通接口不具备线程安全。
- 扩容和 rehash 会修改内部结构。
- 对元素和迭代器的引用可能失效。
- 内部桶结构和节点所有权不暴露给外部 CAS。

若只需线程安全，通常优先选择“`std::mutex + std::unordered_map`”或成熟的 concurrent map，而不是自己手写无锁表。

#### 23. 当前查找的时间复杂度是多少？

设桶内平均节点数为 `alpha`：

- 最佳/平均：`O(1 + alpha)`。
- 最坏：所有 key 落入一个桶，退化为 `O(n)`。

因为桶内链表按 key 排序，查找遇到 `target->key > key` 时可以提前停止。但这不是平衡树，最坏复杂度仍然是线性的。

#### 24. 为什么桶内还要按 key 排序？

排序带来两个好处：

1. `Has` 和 `Find` 可以在遇到更大 key 时提前结束。
2. `Find` 同时返回前驱和插入点，插入时可以直接准备 `new_entry->next`。

代价是插入位置可能不在链表头，CAS 仍然作用于正确的前驱节点。

#### 25. 为什么不在节点内保存哈希值？

若桶内按完整 key 排序，查找比较 key 即可。保存哈希值主要用于：

- 避免高成本 key 的重复比较。
- 快速排除哈希值不同的节点。
- 开放寻址中判断 tombstone 或重新探测。

当前 key 被限制为整数，比较成本低，保存哈希值收益有限。

#### 26. 当前实现有哪些 cache 和扩展性问题？

- 不同桶的对象可能落在相邻 cache line，写热点可能产生 false sharing。
- 同一桶的 CAS 会集中在同一个 `next` 指针上。
- 通用堆分配器可能成为并发瓶颈。
- 链表节点分散分配，cache locality 较差。
- 固定桶数量无法根据负载扩容。
- 所有线程共享同一个 Map 对象，没有线程局部缓存。

优化方向包括：

- 桶级 padding 或 cache-line 对齐。
- 对象池预分配节点。
- 更好的 key 混洗函数。
- 热点桶拆分或分层索引。
- 根据业务规模重新选择数据结构和锁策略。

#### 27. 为什么 `Has` 可以与并发插入和 value 更新同时运行？

`Has` 只遍历不可变的节点结构和 key：

- 已有节点不会在 Map 析构前删除。
- key 发布后不再改变。
- 插入通过 release/acquire 发布完整节点。

因此新插入节点要么可见，要么暂时不可见；不会读到半初始化节点。

但这不意味着 Map 可以与析构并发使用。析构删除所有节点时，所有读者必须先停止。

#### 28. 为什么 Map 析构时不能有并发操作？

析构会遍历并删除全部节点和 value，而其他线程可能仍持有：

- 当前遍历节点。
- `Get` 返回的 value 指针。
- 准备执行 CAS 的前驱指针。

原子指针只能保护单个指针操作，不能让对象销毁自动等待所有潜在读者。

因此 Map 的生命周期需要由上层保证：停止生产者、等待读者退出，再销毁 Map。

#### 29. 新节点 CAS 失败后会不会泄漏？

通常不会。

- 若 `new_entry` 已创建，下一轮若发现相同 key，会在更新成功后删除该节点。
- 若目标位置变化，则继续复用 `new_entry`，直到插入成功。
- 新节点只在一次插入流程内由当前线程拥有。

但异常安全仍有边界：如果已经创建了 `new_entry`，下一轮进入更新分支后 `new V(value)` 抛异常，裸指针 `new_entry` 可能泄漏。工业实现应使用 `std::unique_ptr<Entry>` 作为临时所有权，在发布成功时再 `release()`。

#### 30. 当前右值 `Set` 有没有真正移动 value？

部分场景有：

- 更新已存在 key 时，会执行 `new V(std::forward<V>(value))`。
- 创建新节点时传入的是具名参数 `value`，它本身是左值，因此 `new Entry(key, value)` 会复制。

这意味着新节点路径仍要求 `V` 可复制，与右值重载给人的预期不完全一致。

#### 31. 为什么复制构造 `AtomicHashMap` 被删除？

桶、节点和 value 地址都必须保持稳定，其他线程可能持有内部指针。

若复制 Map，原来的地址关系、所有权和并发同步关系都会被破坏，而且 `Bucket` 包含原子成员和 `unique_ptr`，本身也不适合简单复制。

#### 32. 如果让你重新设计工业版本，会怎么做？

可以先明确业务约束：

- 读多写少还是写多读少。
- 是否允许扩容。
- key 的范围和冲突特征。
- value 是否可复制。
- 是否需要 Erase。
- 是否需要实时性和确定性延迟。
- 是否必须严格 lock-free。

一个稳妥的工程顺序是：

1. 优先评估 `std::mutex`/`shared_mutex + unordered_map` 是否足够。
2. 若读热点明显，再考虑 RCU、epoch 或 sharded map。
3. 只有在有基准测试证明锁竞争确实是瓶颈时，才引入完全无锁结构。
4. 使用 ASan、TSan、压力测试和长时间 soak test 验证生命周期与内存序。
5. 对关键路径记录 CAS 失败率、冲突率、尾延迟和内存占用。

### 更多高概率追问

#### 分片锁、读写锁和当前无锁方案怎么选？

| 方案 | 读并发 | 写并发 | 实现复杂度 | 适用场景 |
| --- | --- | --- | --- | --- |
| 全局 mutex | 低 | 低 | 最低 | 低并发、先保证正确 |
| Bucket/Striped Lock | 中高 | 同桶竞争 | 中 | 通用 concurrent map |
| shared_mutex | 较高 | 较低 | 中 | 读多写少 |
| 当前 CAS 链表 | 高 | 同桶/同键竞争 | 高 | 固定规模、读多写少、需要低尾延迟 |
| RCU/SMR 容器 | 很高 | 需宽限期管理 | 很高 | 热读路径不能阻塞 |

面试中不要默认“无锁一定优于加锁”。应先量化锁竞争、读比例、尾延迟和正确性要求。

#### 为什么固定桶数能简化实现？

固定桶数组避免了：

- rehash 时迁移节点。
- 迁移过程中的读者可见性问题。
- 旧桶和新桶同时存在的双表查找。
- 节点地址变化导致外部指针失效。

代价是：

- 不能按负载扩容。
- 冲突严重时链变长。
- 表大小必须在设计阶段估计。

#### 为什么当前实现不提供单 key 删除？

因为一旦允许 `Erase`，就必须同时解决：

- 读者仍持有被删除 Entry 的问题。
- 前驱 CAS 的 ABA。
- 节点和 value 的安全回收。
- 查找结果 `prev/target` 在删除后的重验证。

当前设计通过“节点只增不删、旧 value 只在同键更新时替换”把链表结构生命周期缩到 Map 析构阶段，但 value 仍遗漏了 SMR。

#### 如何给 SMR 问题写测试？

普通随机压力测试未必能稳定触发问题，通常需要：

1. 让一个读线程在取得内部指针后暂停。
2. 让写线程完成 CAS 并 `delete` 旧值。
3. 恢复读线程并访问旧对象。
4. 用 ASan 检查 heap-use-after-free。

也可以用带同步信号的测试 `V`，在复制赋值中等待写线程完成替换与删除，使交错可重复。

测试分工：

- GTest：组织测试、断言和已知缺陷用例。
- ASan：检测 use-after-free、越界等内存错误。
- TSan：检测未定义的数据竞争。
- ThreadSanitizer 与 AddressSanitizer 应分开构建。
- Stress/soak test：观察长时间高并发下的内存增长和偶发故障。

注意：一次压力测试没有崩溃，只能说明这次没有暴露问题，不能证明无锁算法正确。

### 面试回答模板

如果被要求用一段话总结：

> 这是一个固定容量、分桶的并发哈希表。每个桶用带哨兵的升序链表处理冲突，节点通过 atomic next 指针和 release/acquire 发布，新 key 通过前驱 next 的 CAS 插入，已有 key 通过 value_ptr 的 CAS 原地替换。它的结构操作不含显式互斥锁，通用分配器可能破坏严格 lock-free 保证。当前实现最需要警惕的是 Get 与同 key Set 并发时的 value 生命周期问题：CAS 替换后立即 delete 旧值，读者可能在指针加载后访问已释放对象。工业修复通常会选择读写锁、RCU/hazard pointer、epoch 回收或引用计数所有权，而不是仅依赖 std::atomic<V*>。

### 参考阅读

- [CyberRT 源码解析：原子哈希表 AtomicHashMap](https://zhuanlan.zhihu.com/p/2110466148735230097)
- [C++ 高性能并发编程：无锁哈希表 (AtomicHashMap) 的设计与实现](https://openvela.csdn.net/69c4b44e54b52172bc648c8d.html#_The_SMR_Problem_127)

参考文章的主要启发是：固定桶数、分层指针关系和有序链表定位；读路径没有 CAS 重试；以及 `delete old_val_ptr` 后缺少 SMR 会导致 use-after-free。文中关于“读操作 Wait-Free”的说法，在面试中建议结合元素集合是否仍有并发增长来解释，避免把“无重试”直接等同于严格理论意义上的 Wait-Free。

## 读写锁守卫

`cyber/base/rw_lock_guard.h` 只负责管理锁的生命周期，不实现锁算法。它通过两个模板类把“加锁/解锁”包装成 RAII：

- `ReadLockGuard<RWLock>`：构造时调用 `ReadLock()`，析构时调用 `ReadUnlock()`。
- `WriteLockGuard<RWLock>`：构造时调用 `WriteLock()`，析构时调用 `WriteUnlock()`。

真正的原子状态、CAS 自旋和读者/写者竞争逻辑位于 `cyber/base/atomic_rw_lock.h`。

### 1. 为什么说它是 RAII

RAII 的核心是：

> 把资源的获取绑定到对象构造，把资源的释放绑定到对象析构。

手动加解锁：

```cpp
lock.ReadLock();

if (!Validate()) {
  lock.ReadUnlock();
  return false;
}

Process();
lock.ReadUnlock();
```

缺点是分支多时容易漏掉解锁，异常退出时更容易出错。

Guard 写法：

```cpp
{
  ReadLockGuard<AtomicRWLock> guard(lock);

  if (!Validate()) {
    return false;
  }
  Process();
}
```

无论从作用域正常退出、提前 `return`，还是发生异常，局部 Guard 都会析构，从而调用 `ReadUnlock()`。

### 2. `RWLock` 是模板占位符

模板定义：

```cpp
template <typename RWLock>
class ReadLockGuard {
 public:
  explicit ReadLockGuard(RWLock& lock) : rw_lock_(lock) {
    rw_lock_.ReadLock();
  }

  ~ReadLockGuard() {
    rw_lock_.ReadUnlock();
  }

 private:
  RWLock& rw_lock_;
};
```

这里的 `RWLock` 不是某个已经声明的固定类型，而是模板参数占位符。

使用时：

```cpp
AtomicRWLock lock;
ReadLockGuard<AtomicRWLock> guard(lock);
```

编译器将：

```text
RWLock = AtomicRWLock
```

代入模板，可以理解为生成类似下面的类型：

```cpp
class ReadLockGuard_AtomicRWLock {
 public:
  explicit ReadLockGuard_AtomicRWLock(AtomicRWLock& lock)
      : rw_lock_(lock) {
    rw_lock_.ReadLock();
  }

  ~ReadLockGuard_AtomicRWLock() {
    rw_lock_.ReadUnlock();
  }

 private:
  AtomicRWLock& rw_lock_;
};
```

因此：

```cpp
{
  ReadLockGuard<AtomicRWLock> guard(lock);
}
```

的执行顺序是：

1. Guard 保存锁对象的引用。
2. 调用 `lock.ReadLock()`。
3. 执行临界区。
4. 离开作用域。
5. 调用 `lock.ReadUnlock()`。

### 3. Guard 和锁算法为什么不在同一个文件

`rw_lock_guard.h` 中的代码：

```cpp
rw_lock_.ReadLock();
rw_lock_.ReadUnlock();
```

是依赖于模板参数 `RWLock` 的表达式。C++ 会把对成员函数的完整检查推迟到模板实例化时。

所以定义 `ReadLockGuard` 时不需要看到 `AtomicRWLock` 的完整实现。真正使用：

```cpp
ReadLockGuard<AtomicRWLock>
```

时，编译器才检查：

- `AtomicRWLock` 是否有 `ReadLock()`。
- `AtomicRWLock` 是否有 `ReadUnlock()`。
- Guard 是否有权限调用这两个函数。

如果传入一个没有对应接口的类型：

```cpp
struct WrongLock {};

WrongLock wrong_lock;
ReadLockGuard<WrongLock> guard(wrong_lock);  // 编译失败
```

依赖关系可以表示为：

```text
rw_lock_guard.h
  -> 定义通用 RAII 模板

atomic_rw_lock.h
  -> 定义具体锁状态和算法
  -> 包含 rw_lock_guard.h
  -> 授权对应 Guard 访问私有加解锁函数
```

### 4. 私有函数和 friend 如何连接 Guard

`AtomicRWLock` 将加解锁函数设为私有：

```cpp
private:
  void ReadLock();
  void WriteLock();
  void ReadUnlock();
  void WriteUnlock();
```

普通业务代码不能直接调用，否则会产生访问权限错误。

`AtomicRWLock` 同时声明：

```cpp
friend class ReadLockGuard<AtomicRWLock>;
friend class WriteLockGuard<AtomicRWLock>;
```

因此完整的调用链是：

```text
ReadLockGuard 构造
    -> AtomicRWLock::ReadLock()

ReadLockGuard 析构
    -> AtomicRWLock::ReadUnlock()

WriteLockGuard 构造
    -> AtomicRWLock::WriteLock()

WriteLockGuard 析构
    -> AtomicRWLock::WriteUnlock()
```

这种设计限制业务代码只能通过 RAII 使用锁，降低忘记解锁的概率。

### 5. 为什么禁止复制 Guard

两个 Guard 类都删除了拷贝构造和拷贝赋值：

```cpp
ReadLockGuard(const ReadLockGuard&) = delete;
ReadLockGuard& operator=(const ReadLockGuard&) = delete;
```

如果 Guard 可以复制，同一个锁可能被解锁两次：

```cpp
auto guard2 = guard1;

// guard1 析构：ReadUnlock()
// guard2 析构：ReadUnlock()
```

这会导致锁计数错误，甚至同时进入多个写者。

当前 Guard 还声明了用户自定义析构函数，因此隐式移动构造也会被抑制，实际上不可复制也不可移动。

### 6. 为什么成员是引用

```cpp
RWLock& rw_lock_;
```

Guard 不拥有锁：

- 引用保证锁对象必须由外部提供。
- 引用不能为空。
- Guard 创建后不能改绑到另一把锁。
- 不增加锁对象的生命周期。

因此锁对象必须活得比 Guard 更久。

错误示例：

```cpp
ReadLockGuard<AtomicRWLock> MakeGuard() {
  AtomicRWLock local_lock;
  return ReadLockGuard<AtomicRWLock>(local_lock);
}
```

函数返回后局部锁已经销毁，Guard 内部的引用会悬空。

### 7. `AtomicRWLock` 的状态编码

`AtomicRWLock` 用一个原子整数表示读写状态：

```cpp
std::atomic<int32_t> lock_num_{0};
```

| `lock_num_` | 含义 |
| ---: | --- |
| `0` | 空闲，没有读者或写者 |
| `> 0` | 当前有 N 个读者 |
| `-1` | 当前有一个写者，独占 |

对应操作：

```text
ReadLock():
    lock_num_ 从 0 或正数增加 1

ReadUnlock():
    lock_num_ 减 1

WriteLock():
    lock_num_ 从 0 改为 -1

WriteUnlock():
    lock_num_ 从 -1 增加 1，恢复为 0
```

具体实现使用 CAS：

```cpp
lock_num_.compare_exchange_weak(...)
```

如果 CAS 失败，说明其他读者或写者修改了状态，需要重新读取并重试。

### 8. 为什么写锁要等待所有读者

写操作要求独占：

```text
读者A: lock_num_ = 1
读者B: lock_num_ = 2
写者:  希望 CAS(0 -> -1)
```

此时写者的 expected 是 `0`，但实际值是 `2`，CAS 失败，写者只能等待。

直到：

```text
读者A ReadUnlock: 2 -> 1
读者B ReadUnlock: 1 -> 0
```

写者才能成功执行：

```text
CAS(0 -> -1)
```

### 9. 写者优先和读者饥饿

如果读者持续到来，写者可能一直等不到 `lock_num_ == 0`，这叫写者饥饿。

CyberRT 使用：

```cpp
std::atomic<uint32_t> write_lock_wait_num_;
bool write_first_;
```

当 `write_first_ == true` 时，已有写者等待的情况下，新读者不会继续抢占，从而降低写者饥饿概率。

如果 `write_first_ == false`，读者优先，读吞吐可能更高，但写者等待时间可能变长。

“优先”不等于严格公平：

- 不保证 FIFO。
- 不保证完全无饥饿。
- 仍依赖 CAS 竞争和操作系统调度。

### 10. Guard 与标准库的对应关系

现代 C++ 已经提供等价或更完整的 RAII 工具：

| 用途 | 标准库工具 | 起始版本 |
| --- | --- | --- |
| 独占锁，不可手动解锁 | `std::lock_guard` | C++11 |
| 独占锁，可延迟加锁或提前解锁 | `std::unique_lock` | C++11 |
| 多个互斥量同时加锁 | `std::scoped_lock` | C++17 |
| 定时读写锁 | `std::shared_timed_mutex` | C++14 |
| 非定时读写锁 | `std::shared_mutex` | C++17 |
| 共享/读锁守卫 | `std::shared_lock` | C++14 |

当前项目使用 C++20，在普通业务代码中可以直接写：

```cpp
#include <mutex>
#include <shared_mutex>

std::shared_mutex rw_mutex;

{
  std::shared_lock<std::shared_mutex> guard(rw_mutex);
  ReadData();
}

{
  std::lock_guard<std::shared_mutex> guard(rw_mutex);
  WriteData();
}
```

CyberRT 自定义 Guard 的主要价值是：

- 兼容自己的 `AtomicRWLock`。
- 支持写者优先配置。
- 使用自旋 CAS，适合部分低延迟场景。
- 通过私有函数和 friend 强制业务代码使用 RAII。

### 11. Guard 解决什么，不解决什么

Guard 解决：

- 正常作用域退出自动解锁。
- 提前 `return` 自动解锁。
- 异常退出自动解锁。
- 禁止复制导致重复解锁。

Guard 不解决：

- 多把锁的加锁顺序死锁。
- 读者和写者之间的公平性。
- 读锁升级为写锁。
- 普通锁的递归重入。
- 持锁期间执行耗时任务造成的性能问题。
- 锁对象本身的生命周期。

这些语义由具体锁类型和调用者负责。

### 12. 和当前哈希表的关系

如果使用桶级锁解决 value 生命周期问题，锁必须覆盖内部值的实际访问过程：

```cpp
bool Get(K key, V* output) {
  ReadLockGuard<AtomicRWLock> guard(lock_);

  Entry* target = FindEntry(key);
  if (target == nullptr) {
    return false;
  }

  *output = *target->value_ptr.load();
  return true;
}
```

不能只保护指针加载：

```cpp
V* value;
{
  ReadLockGuard<AtomicRWLock> guard(lock_);
  value = target->value_ptr.load();
}

*output = *value;  // 锁已经释放，仍可能被写者删除
```

写操作则需要使用写锁覆盖替换和删除：

```cpp
void Set(K key, const V& value) {
  WriteLockGuard<AtomicRWLock> guard(lock_);

  // 替换 value_ptr 并删除旧 value
}
```

### 13. 面试问答

#### 为什么 Guard 模板不需要包含 `AtomicRWLock`？

因为 Guard 只使用模板参数 `RWLock`，成员函数检查会延迟到实例化时。`atomic_rw_lock.h` 反过来包含 Guard，并提供具体类型和 friend 权限。

#### 为什么构造函数中加锁，析构函数中解锁？

这样能把锁和栈对象生命周期绑定，保证所有正常退出路径自动释放，避免遗漏和异常泄漏。

#### 为什么 Guard 保存引用而不是拥有锁？

锁应该由业务对象持有，Guard 只是一段临时的所有权凭证。如果把锁放入 Guard，就无法实现多个函数共享同一把锁。

#### 为什么 Guard 不可复制？

复制会造成多个 Guard 对同一次加锁执行多次解锁，破坏锁状态。

#### `ReadLockGuard` 和 `WriteLockGuard` 的主要区别是什么？

它们只在构造和析构时调用的接口不同，本身都只是 RAII 外壳；真正的互斥规则由 `AtomicRWLock` 实现。

#### 为什么 `lock_num_` 可以用一个整数表示读写锁？

因为在“写者最多一个”的约束下，状态可以编码为：

- `0`：空闲。
- 正数：读者数量。
- `-1`：唯一写者。

#### 这个 Guard 和 `std::shared_lock` 一样吗？

职责相同，都是 RAII 读锁守卫。区别是当前 Guard 服务于 CyberRT 自定义锁，标准 `std::shared_lock` 服务于标准共享互斥量。

## AtomicRWLock 读写锁算法

`AtomicRWLock` 用一个原子整数编码读写状态：

```cpp
std::atomic<int32_t> lock_num_{0};
std::atomic<uint32_t> write_lock_wait_num_{0};
```

状态含义：

| `lock_num_` | 含义 |
| ---: | --- |
| `0` | 当前空闲 |
| `N > 0` | 当前有 N 个读者 |
| `-1` | 当前有一个写者独占 |

所有读者共享锁，写者必须等到状态变为 0，才能通过 CAS 将状态改为 -1。

### 1. 读锁的状态变化

读锁不是把状态固定写成某个值，而是把当前读者计数加一：

```text
0 -> 1
1 -> 2
2 -> 3
```

[ReadLock](/home/ypj/mini_CyberRT/base/atomic_rw_lock.h:39) 的核心 CAS 是：

```cpp
lock_num_.compare_exchange_weak(
    lock_num,
    lock_num + 1,
    std::memory_order_acq_rel,
    std::memory_order_relaxed);
```

假设当前 `lock_num = 2`：

```text
expected = 2
desired  = 3
```

如果 CAS 成功，说明读者数从 2 增加到 3。

如果两个读者同时从 2 开始竞争：

```text
读者A：CAS(2 -> 3) 成功
读者B：CAS(2 -> 3) 失败
```

读者 B 的 expected 会被更新为 3，下一轮变为：

```text
CAS(3 -> 4)
```

因此多个读者可以同时持有读锁。

### 2. 写者持锁时读者如何等待

写者持锁时：

```text
lock_num_ = -1
```

读锁等待条件：

```cpp
lock_num < RW_LOCK_FREE
```

等价于：

```cpp
lock_num < 0
```

写者通过 [WriteUnlock](/home/ypj/mini_CyberRT/base/atomic_rw_lock.h:81) 执行：

```cpp
lock_num_.fetch_add(1);
```

把状态从：

```text
-1 -> 0
```

此后读者才能把 0 增加到 1。

### 3. 写者优先读锁

默认构造下：

```text
write_first_ = true
```

读锁需要同时满足：

```cpp
lock_num >= 0
write_lock_wait_num_ == 0
```

也就是说：

- 没有写者持锁。
- 没有写者正在等待。

即使当前只有三个读者、暂时没有写者持锁，只要：

```text
lock_num_ = 3
write_lock_wait_num_ = 1
```

新的读者也不会继续进入。这样可以等已有读者退出，让等待中的写者取得 `0 -> -1` 的机会。

写者优先并不等于严格公平：

- 写者之间没有 FIFO 排队。
- 新读者仍可能在写者增加等待计数之前抢先进入。
- 持续写操作也可能导致读者饥饿。

### 4. 读者优先读锁

当：

```cpp
write_first_ = false;
```

读锁只检查：

```cpp
lock_num < 0
```

只要当前没有写者持锁，新读者就可以持续增加计数，不必等待排队中的写者。

优点：

- 提高读吞吐。
- 缩短纯读场景的等待。

风险：

- 读者持续到来时，`lock_num_` 可能长期不归零。
- 写者可能一直无法完成 `CAS(0 -> -1)`。

### 5. 写锁如何等待所有读者

[WriteLock](/home/ypj/mini_CyberRT/base/atomic_rw_lock.h:66) 的 CAS：

```cpp
lock_num_.compare_exchange_weak(
    rw_lock_free,
    WRITE_EXCLUSIVE,
    std::memory_order_acq_rel,
    std::memory_order_relaxed);
```

初值：

```text
rw_lock_free = 0
WRITE_EXCLUSIVE = -1
```

所以 CAS 的语义是：

```text
只有 lock_num_ == 0 时，才改成 -1
```

如果当前有三个读者：

```text
lock_num_ = 3
```

写者 CAS 失败。失败后 expected 会变成 3，因此必须执行：

```cpp
rw_lock_free = RW_LOCK_FREE;
```

重新把 expected 设置为 0，继续等待所有读者退出。

不能直接执行：

```cpp
CAS(3 -> -1)
```

因为这样会在读者仍持有锁时错误地获得独占写锁。

### 6. 写等待计数

写者进入竞争前执行：

```cpp
write_lock_wait_num_.fetch_add(1);
```

表示多了一个等待写者。

成功获得写锁后执行：

```cpp
write_lock_wait_num_.fetch_sub(1);
```

表示该写者从等待状态转为持锁状态。

状态示例：

```text
lock_num_ = 3
write_lock_wait_num_ = 2

三个读者退出后：
lock_num_ = 0

写者A：
CAS(0 -> -1) 成功
write_lock_wait_num_ 从 2 变成 1

写者B仍在等待。
```

### 7. 自旋与 yield

读锁和写锁都统计连续失败次数：

```cpp
static const uint32_t MAX_RETRY_TIMES = 5;
```

达到阈值后执行：

```cpp
std::this_thread::yield();
```

作用：

- 主动让出 CPU。
- 避免等待锁的线程一直空转。

不等于：

- 固定休眠。
- 条件变量等待。
- 严格实时调度。
- 锁请求 FIFO。

### 8. 内存序

成功 CAS 使用：

```cpp
std::memory_order_acq_rel
```

acquire 部分保证：

- 获得锁之后，后续临界区读取不会被重排到加锁之前。
- 写者释放写锁前的数据修改，可以被后续获得锁的线程看见。

release 部分是偏保守的发布语义。

失败使用：

```cpp
std::memory_order_relaxed
```

因为 CAS 失败后不会进入临界区，只需要重新读取状态并等待。

`ReadUnlock` 和 `WriteUnlock` 当前使用默认内存序：

```cpp
lock_num_.fetch_sub(1);
lock_num_.fetch_add(1);
```

默认是 `std::memory_order_seq_cst`，比最低要求的 release 更强。

### 9. 完整状态转换

```text
空闲：
lock_num_ = 0

三个读者进入：
0 -> 1 -> 2 -> 3

写者等待：
write_lock_wait_num_ += 1
CAS(0 -> -1) 失败

读者退出：
3 -> 2 -> 1 -> 0

写者获得锁：
CAS(0 -> -1)
lock_num_ = -1

写者释放：
WriteUnlock()
-1 -> 0
```

### 10. 和 Guard 的配合

业务代码：

```cpp
{
  ReadLockGuard<AtomicRWLock> guard(lock);
  ReadSharedData();
}
```

对应：

```text
构造 Guard -> ReadLock()
离开作用域 -> ReadUnlock()
```

写操作：

```cpp
{
  WriteLockGuard<AtomicRWLock> guard(lock);
  ModifySharedData();
}
```

对应：

```text
构造 Guard -> WriteLock()
离开作用域 -> WriteUnlock()
```

### 11. 已知限制

`AtomicRWLock` 是自旋读写锁，不是完整公平锁。

- 等待中的线程持续消耗 CPU。
- 写者优先只降低写者饥饿概率，不保证公平。
- 写者之间没有 FIFO。
- `lock_num_` 是共享热点，所有读者都要修改同一 cache line。
- 通用 `AtomicRWLock` 不可重入。
- 持有读锁后升级写锁会发生死锁。
- 持有写锁后再次申请读锁或写锁也会等待自己。
- `WriteUnlock` 必须且只能执行一次，否则状态计数会被破坏。

### 12. 标准库替代

当前项目使用 C++20，可以使用：

```cpp
std::shared_mutex mutex;

{
  std::shared_lock<std::shared_mutex> guard(mutex);
  // 读
}

{
  std::lock_guard<std::shared_mutex> guard(mutex);
  // 写
}
```

自定义 `AtomicRWLock` 的价值主要是：

- 兼容 CyberRT 原有代码。
- 提供自旋等待和 `yield()` 策略。
- 显式支持写者优先模式。
- 研究无锁原子状态机。

在自己的新代码中，除非基准测试证明标准库不适合，否则应优先评估 `std::shared_mutex` 或普通 `std::mutex`。

### 13. 面试问答

#### 为什么 read lock 能让多个读者同时进入？

读锁通过 CAS 把正数读者计数加一，而不是把状态改成独占值。

#### 为什么 write lock 的 expected 必须是 0？

写者必须确认没有任何读者和其他写者，才能把状态改成 -1。

#### 为什么 write CAS 失败后要重新设置 expected？

CAS 失败会把当前状态写回 expected。如果不重置为 0，下一轮可能错误地在读者仍存在时尝试 `N -> -1`。

#### `write_lock_wait_num_` 有什么作用？

写者优先模式下，新读者看到有写者等待时暂缓进入，给写者创造读者计数归零的机会。

#### 这个锁是无锁的吗？

加解锁通过原子 CAS 完成，不使用 `std::mutex`，但写者竞争不到时会自旋等待，写锁本身具有阻塞特性，不能简单等同于 lock-free 数据结构。

#### 可以在持有读锁时升级为写锁吗？

不能。写者会等待所有读者退出，包括当前线程自己的读锁，因此会死锁。

## 基础工具宏 macros.h

`base/macros.h` 不是一个完整的数据结构，而是 CyberRT 基础库中的跨平台工具集合，主要包含：

- 分支预测提示。
- cache line 大小和内存对齐。
- 成员函数类型探测。
- CPU 自旋提示。
- 带失败检查的原始内存分配。

理解这个文件时，应分别掌握每组工具解决的实际问题，而不是记忆宏定义。

### 1. `cyber_likely` 与 `cyber_unlikely`

现代实现保留原有表达式宏：

```cpp
#define cyber_likely(expression) \
  (__builtin_expect(!!(expression), 1))

#define cyber_unlikely(expression) \
  (__builtin_expect(!!(expression), 0))
```

使用方式：

```cpp
if (cyber_unlikely(pointer == nullptr)) {
  return false;
}

if (cyber_likely(pointer != nullptr)) {
  Process(pointer);
}
```

它向编译器提供静态分支概率：

- `cyber_likely` 表示条件通常为真。
- `cyber_unlikely` 表示条件通常是冷路径。

编译器可能据此调整：

- 指令顺序。
- 基本块布局。
- 跳转方向。
- 静态分支预测信息。

它不会改变：

- 条件表达式的真假。
- 函数调用次数。
- 分支执行语义。

使用这一工具时需要谨慎：

- 猜错时会降低热点路径性能。
- 现代 CPU 有运行时分支预测。
- 没有性能数据时不应到处添加。
- C++20 可以使用 `[[likely]]` 和 `[[unlikely]]`。

C++20 写法：

```cpp
if (error) [[unlikely]] {
  HandleError();
}

if (normal_path) [[likely]] {
  Process();
}
```

保留表达式宏的原因是兼容旧调用 `cyber_likely(condition)`，因为 `[[likely]]` 只能用于语句位置，不能直接替换所有表达式。

### 2. `CACHELINE_SIZE` 和 false sharing

当前定义：

```cpp
constexpr std::size_t kCacheLineSize = 64;
#define CACHELINE_SIZE ::cyber::base::kCacheLineSize
```

旧代码可以继续使用：

```cpp
alignas(CACHELINE_SIZE) std::atomic<uint64_t> head_;
alignas(CACHELINE_SIZE) std::atomic<uint64_t> tail_;
```

它主要解决 false sharing。

假设两个线程分别频繁修改：

```cpp
head_;
tail_;
```

如果两个变量位于同一条 cache line：

```text
cache line: [ head_ | tail_ | other data ]
```

即使两个线程没有修改同一个变量，也会因为修改同一 cache line 而触发缓存一致性同步。

对齐后：

```text
cache line A: head_
cache line B: tail_
```

不同线程可以分别持有不同 cache line，减少 cache line ping-pong。

需要理解：

- 64 字节是 x86 和许多 ARM 平台的常见 cache line 大小。
- 不是所有平台都严格是 64 字节。
- C++17 提供 `std::hardware_destructive_interference_size`。
- 标准库常量仍可能受编译器和 ABI 选项影响。
- 跨动态库传递带该对齐的结构时需要固定 ABI。
- 过度 padding 会增加内存占用和 cache 浪费。

### 3. `cpu_relax`

现代实现根据架构选择自旋提示：

```cpp
inline void CpuRelax() noexcept {
#if x86
  _mm_pause();
#elif aarch64
  asm volatile("yield" ::: "memory");
#else
  std::this_thread::yield();
#endif
}
```

旧接口仍是：

```cpp
cpu_relax();
```

主要用于：

```cpp
while (!ready.load(std::memory_order_acquire)) {
  cpu_relax();
}
```

作用包括：

- 降低流水线压力。
- 减少自旋等待功耗。
- 减少超线程资源争抢。
- 给处理器更多机会处理其他核心或硬件线程。

需要区分：

| 操作 | 含义 |
| --- | --- |
| `cpu_relax` / `PAUSE` / `YIELD` | CPU 级自旋提示，通常不切换操作系统线程 |
| `std::this_thread::yield()` | 操作系统调度提示，可能切换到其他线程 |
| `sleep_for()` | 主动睡眠一段时间 |
| 条件变量等待 | 阻塞直到收到通知或超时 |

它不是“让线程休眠”，也不能替代条件变量。

### 4. `DEFINE_TYPE_TRAIT`

保留的调用方式：

```cpp
DEFINE_TYPE_TRAIT(HasShutdown, Shutdown)
```

使用方式：

```cpp
static_assert(HasShutdown<MyClass>::value);
```

现代实现改为：

```cpp
template <typename T, typename = void>
struct HasShutdown : std::false_type {};

template <typename T>
struct HasShutdown<
    T, detail::VoidT<decltype(&T::Shutdown)>>
    : std::true_type {};
```

核心机制是 SFINAE：

1. 编译器尝试形成 `&T::Shutdown`。
2. 如果成员存在且可取地址，优先匹配 true 特化。
3. 如果成员不存在，替换失败，但不会让整个编译失败。
4. 编译器退回 false 主模板。

这个工具只能检测：

```text
成员是否存在且能够形成地址
```

它不能完整验证：

```text
这个成员能否用特定参数调用
返回值是否符合要求
是否具有正确的 const 限定
```

例如检测到 `Shutdown` 存在，不一定表示：

```cpp
object.Shutdown();
```

一定能这样调用。如果成员是：

```cpp
void Shutdown(int mode);
```

旧 trait 仍可能返回 true，但无参调用会编译失败。

C++20 可以用 concept 更准确地验证完整调用表达式：

```cpp
template <typename T>
concept HasShutdown = requires(T& object) {
  object.Shutdown();
};
```

Concept 的优势：

- 语法更直观。
- 可以验证参数和表达式。
- 错误信息更易读。
- 不需要旧式重载探测技巧。
- 可以作为模板约束直接参与重载决议。

### 5. `CheckedMalloc` 和 `CheckedCalloc`

普通分配：

```cpp
void* ptr = std::malloc(size);
if (ptr == nullptr) {
  // 必须手动处理失败
}
```

封装后：

```cpp
void* ptr = CheckedMalloc(size);
```

失败时抛出：

```cpp
std::bad_alloc
```

`CheckedCalloc` 还检查乘法溢出：

```cpp
if (num > SIZE_MAX / size) {
  throw std::bad_array_new_length();
}
```

避免：

```text
num * size 溢出后得到很小的值，
底层只分配了不足的内存
```

工业实现同时提供：

```cpp
cyber::base::CheckedMalloc(...);
```

以及旧全局接口：

```cpp
::CheckedMalloc(...);
```

这是为了兼容原有调用，同时允许新代码使用命名空间。

### 6. malloc/calloc 与对象生命周期

这是面试中最重要的坑之一。

以下代码只分配了原始内存：

```cpp
auto* objects = static_cast<T*>(
    CheckedCalloc(count, sizeof(T)));
```

但 `T` 的对象还没有构造。

对于非平凡类型：

```cpp
for (std::size_t i = 0; i < count; ++i) {
  new (&objects[i]) T();
}
```

释放前：

```cpp
for (std::size_t i = 0; i < count; ++i) {
  objects[i].~T();
}
std::free(objects);
```

理解链路：

```text
malloc/calloc
  -> 分配原始字节存储
placement new
  -> 开始对象生命周期
显式析构
  -> 结束对象生命周期
free
  -> 释放原始存储
```

不能直接把 `malloc` 返回的内存当作已经构造的 `std::string`、`std::vector` 或自定义类。

### 7. 现代重构与兼容性

当前实现保留：

- `cyber_likely`
- `cyber_unlikely`
- `CACHELINE_SIZE`
- `DEFINE_TYPE_TRAIT`
- 全局 `cpu_relax`
- 全局 `CheckedMalloc/CheckedCalloc`

同时增加：

- `cyber::base::kCacheLineSize`
- `cyber::base::detail::CpuRelax()`
- 命名空间版本的 checked allocation
- C++17 及以上启用 `[[nodiscard]]`
- C++14 的 `void_t` 回退
- `CheckedCalloc` 乘法溢出检查
- 非 x86/AArch64 平台的 `std::this_thread::yield()` 回退

因此旧调用不需要立即迁移，新代码可以逐步使用更安全的命名空间接口。

### 8. 常见面试题

#### `__builtin_expect` 会改变程序逻辑吗？

不会，只影响优化和代码布局。分支预测错误可能影响性能，但不会改变条件真假。

#### 什么是 false sharing？

多个线程修改同一 cache line 中不同变量，导致缓存一致性协议频繁同步。

#### `alignas(64)` 一定在所有平台最优吗？

不一定。64 是常见值，但应由目标平台 cache line 和性能测试决定。

#### `cpu_relax` 和 `yield` 有什么区别？

`cpu_relax` 是 CPU 级提示，不主动切换线程；`yield` 会通知操作系统调度器。

#### SFINAE 是什么？

模板替换失败不是硬错误，编译器会继续寻找其他可行重载。Traits 利用这一规则检测成员或表达式。

#### concept 比 SFINAE 好在哪里？

Concept 能表达完整约束，错误信息更清晰，约束可以组合，并直接参与模板重载。

#### malloc 返回的内存为什么不能直接使用对象？

因为原始存储分配不会启动非平凡对象的生命周期。必须 placement new 构造，析构后才能 free。

#### `calloc` 的零初始化是否等于对象构造？

不等于。字节清零只把内存置零，不会调用构造函数，也不会建立类类型对象的语义状态。

### 9. 30 秒回答模板

> `macros.h` 是 CyberRT 的跨平台基础工具集合。它用 `__builtin_expect` 提供分支优化提示，用 cache line 对齐避免 false sharing，用 SFINAE 检测成员函数，用 PAUSE/YIELD 优化自旋等待，并把 malloc/calloc 失败转换为 C++ 异常。重构时我保留了旧宏和全局函数接口，同时增加命名空间 API、C++14 回退、C++17 nodiscard 和 calloc 溢出检查，兼顾现代写法和兼容性。

## BoundedQueue 有界队列

交互式可视化见：

[打开 BoundedQueue、head、tail、commit 与 GetIndex 图解](./bounded_queue_ring_buffer.html)

`BoundedQueue` 是固定容量的环形队列，使用三个原子逻辑序号协调多生产者和多消费者：

- `head_`：最后一个已经被消费的逻辑序号。
- `tail_`：生产者下一次预留的逻辑边界。
- `commit_`：已经连续完成发布的数据边界。

队列不保存“当前有多少元素”的独立原子计数，而是通过这些逻辑序号计算。

### 1. 环形数组和逻辑序号

初始化容量：

```cpp
queue.Init(size);
```

底层数组大小不是 `size`，而是：

```cpp
pool_size_ = size + 2;
```

额外两个位置用于维护 head 和 tail 边界。

初始状态：

```cpp
head_ = 0;
tail_ = 1;
commit_ = 1;
```

有效数据数量：

```cpp
tail_ - head_ - 1
```

初始时：

```text
1 - 0 - 1 = 0
```

### 2. GetIndex 的作用

队列操作使用不断增长的逻辑序号：

```text
0, 1, 2, 3, ...
```

物理数组必须循环使用，所以需要映射：

```cpp
return num - (num / pool_size_) * pool_size_;
```

它等价于：

```cpp
return num % pool_size_;
```

例如 `pool_size_ = 10`：

| 逻辑序号 | 物理下标 |
| ---: | ---: |
| 8 | 8 |
| 9 | 9 |
| 10 | 0 |
| 11 | 1 |

`GetIndex` 主要用于：

- 检查队列是否已满。
- 找到生产者写入的物理槽位。
- 找到消费者读取的物理槽位。

如果 `pool_size_` 为 2 的幂，可以进一步优化成掩码：

```cpp
index = sequence & (pool_size_ - 1);
```

但当前队列容量由运行期参数决定，因此使用取模映射。

### 3. head、tail、commit 的直观关系

```text
head_                 commit_              tail_
  |                      |                   |
  H ---- 已提交数据 ---- C ---- 在途写入 ---- T
```

- `(head_, commit_)`：消费者可读取的数据。
- `[commit_, tail_)`：生产者已经预留，但还没有连续发布的数据。
- `tail_` 可以领先 `commit_`。
- `head_` 和 `tail_` 不是固定哨兵对象，而是会不断推进的逻辑边界。

### 4. Init 做了什么

核心步骤：

```cpp
pool_size_ = size + 2;
pool_ = static_cast<T*>(
    std::calloc(pool_size_, sizeof(T)));

for (std::size_t i = 0; i < pool_size_; ++i) {
  new (&pool_[i]) T();
}

wait_strategy_.reset(strategy);
```

这里同时涉及两层资源：

1. `calloc` 分配原始字节存储。
2. placement new 启动 `T` 对象生命周期。

析构时必须先显式调用每个对象的析构函数，再调用 `std::free`。

`Init` 还接收等待策略：

```cpp
queue.Init(size, new BlockWaitStrategy());
```

裸指针表示所有权转移，`unique_ptr` 会负责析构策略。

### 5. Enqueue 的三个阶段

原版 `Enqueue(const T&)`：

```cpp
uint64_t old_tail = tail_.load(std::memory_order_acquire);

do {
  uint64_t new_tail = old_tail + 1;

  if (GetIndex(new_tail) == GetIndex(head_.load())) {
    return false;
  }
} while (!tail_.compare_exchange_weak(
    old_tail, new_tail,
    std::memory_order_acq_rel,
    std::memory_order_relaxed));

pool_[GetIndex(old_tail)] = element;

do {
  old_commit = old_tail;
} while (!commit_.compare_exchange_weak(
    old_commit, new_tail,
    std::memory_order_acq_rel,
    std::memory_order_relaxed));

wait_strategy_->NotifyOne();
```

分为：

```text
1. tail CAS：预留唯一逻辑序号
2. 普通赋值：把数据写入物理槽位
3. commit CAS：连续发布数据
```

#### 满队列判断

```cpp
GetIndex(new_tail) == GetIndex(head_)
```

如果生产者下一步会追上消费者，说明队列已满。

比较的是物理位置，而不是逻辑序号。

#### tail CAS 的作用

多个生产者可能同时入队：

```text
A 获得序号 1
B 获得序号 2
C 获得序号 3
```

tail CAS 保证每个生产者获得唯一槽位，不会同时写同一个物理位置。

#### 写入并不表示消费者可见

tail CAS 成功后，槽位已经被预留，但此时可能：

- 数据还没有写入。
- 槽位仍然保留上一轮的旧值。
- commit 还没有推进。

消费者不能读取。

#### commit CAS 的作用

生产者完成写入后尝试：

```text
commit_: old_tail -> new_tail
```

但 commit 只能按连续序号推进。

例如 A 和 B 分别预留序号 1、2：

```text
head_   = 0
tail_   = 3
commit_ = 1
```

B 即使先写完，也不能直接：

```text
commit_: 1 -> 3
```

必须等 A 先提交：

```text
commit_: 1 -> 2
```

然后 B 才能：

```text
commit_: 2 -> 3
```

commit 是连续发布屏障，防止消费者读取在途写入造成的数据空洞。

#### cyber_unlikely 的作用

```cpp
cyber_unlikely(!commit_.compare_exchange_weak(...))
```

表示正常情况下当前生产者就是 commit 的下一个连续位置，CAS 通常成功；失败是乱序生产者造成的慢路径。

它只是编译器分支提示，不改变正确性。

在大量乱序生产者场景中，失败可能持续发生，因此工业实现可以考虑在重试中加入 `cpu_relax()` 或 `yield()`。

#### 为什么通知消费者

commit CAS 成功后调用：

```cpp
wait_strategy_->NotifyOne();
```

数据发布发生在 commit CAS 中，通知只负责让等待线程醒来重新检查：

```text
commit 已推进
  -> NotifyOne
  -> 消费者醒来
  -> 重新调用 Dequeue
```

通知本身不传递业务数据。

### 6. 右值 Enqueue

右值版本流程完全相同，只把写入改成：

```cpp
pool_[GetIndex(old_tail)] = std::move(element);
```

减少一次复制，但 tail 和 commit 协议不变。

### 7. Enqueue 的异常安全问题

如果 tail CAS 成功，但槽位赋值抛异常：

```cpp
pool_[GetIndex(old_tail)] = element;
```

逻辑序号已经被预留，但 commit 无法推进。

后续生产者可能一直等待这个缺失的序号，消费者也无法越过它。

因此 `T` 的赋值最好满足：

```cpp
noexcept
```

或者队列需要实现回滚或跳过协议。当前原版没有处理这种异常。

### 8. Dequeue 的流程

```cpp
uint64_t old_head = head_.load(std::memory_order_acquire);

do {
  uint64_t new_head = old_head + 1;

  if (new_head == commit_.load(std::memory_order_acquire)) {
    return false;
  }

  *element = pool_[GetIndex(new_head)];
} while (!head_.compare_exchange_weak(
    old_head, new_head,
    std::memory_order_acq_rel,
    std::memory_order_relaxed));
```

步骤：

1. 下一条数据序号是 `head_ + 1`。
2. 如果它等于 commit，说明没有已发布数据。
3. 通过 GetIndex 找到物理槽位。
4. 复制数据到输出参数。
5. CAS 推进 head，声明该序号已被消费。

head 推进后会释放对应槽位，使生产者可以复用。

### 9. Dequeue 为什么检查 commit

`tail_` 表示预留进度，不表示数据可读进度。

例如：

```text
head_   = 0
tail_   = 3
commit_ = 1
```

虽然序号 1、2 可能已经写入，但消费者仍只能看到空队列。

消费者只信任连续发布边界 commit。

### 10. 多消费者与 head CAS

两个消费者可能同时从同一个 head 开始：

```text
A: old_head = 0，new_head = 1
B: old_head = 0，new_head = 1
```

只有其中一个 CAS 能成功：

```text
head_: 0 -> 1
```

失败者重新读取 head，尝试下一条数据。

因此同一个逻辑序号只能被一个消费者成功取走。

### 11. Dequeue 先复制后 CAS 的问题

当前顺序：

```cpp
*element = pool_[GetIndex(new_head)];

head_.compare_exchange_weak(...);
```

多消费者竞争时，失败者可能已经修改输出参数。

例如队列只有一项：

```text
A 复制成功并 CAS 成功
B 也复制了这一项，但 CAS 失败
B 重新检查后发现队列为空并返回 false
```

此时 B 的函数返回 false，但输出对象可能已经被这一项覆盖。

更安全的写法是先把数据复制到局部临时对象，只有 head CAS 成功后再写输出：

```cpp
T candidate = pool_[GetIndex(new_head)];

if (head_.compare_exchange_weak(...)) {
  *element = std::move(candidate);
  return true;
}
```

这仍然会重复读取，但至少失败时不会污染输出参数。

若改成“先 CAS 再读取”，需要保证复制或赋值不会抛异常，否则已推进 head 后可能丢失元素。

### 12. Dequeue 后缺少生产者通知

成功出队释放了空间，但原版 Dequeue 没有调用：

```cpp
wait_strategy_->NotifyOne();
```

使用 Sleep 策略时，生产者会定时醒来检查。

使用纯 Block 策略时，等待空间的生产者可能在消费者出队后仍继续睡眠。

工业实现通常需要在成功 Dequeue 后通知等待生产者。

### 13. Size 和 Empty 的边界

原版：

```cpp
Size() = tail_ - head_ - 1;
Empty() = Size() == 0;
```

多生产者在途写入时，tail 可能领先 commit，因此 Size 可能包含尚未提交的槽位。

消费者可出队数量更准确地表示为：

```cpp
commit_ - head_ - 1
```

### 14. WaitEnqueue 和 WaitDequeue

普通 Enqueue/Dequeue 失败后立即返回。

等待版本将它们放进循环：

```cpp
while (!break_all_wait_) {
  if (TryOperation()) {
    return true;
  }

  if (wait_strategy_->EmptyWait()) {
    continue;
  }

  return false;
}
```

因此：

- `WaitDequeue` 在队列空时等待。
- `WaitEnqueue` 在队列满时等待。
- 每次醒来都重新执行真实状态检查。

### 15. BoundedQueue 面试总结

> 这是一条固定容量的 MPMC 环形队列。tail CAS 给生产者分配唯一逻辑序号，数据写入 GetIndex 映射的物理槽位后，commit 按连续序号发布，保证消费者不会看到乱序写入的空洞。head 记录最后消费位置，消费者通过 head CAS 抢占唯一消费权并释放槽位。当前实现仍存在赋值异常后 commit 卡住、Dequeue 失败可能污染输出参数，以及出队后未通知等待生产者等问题。

## WaitStrategy 等待策略

`WaitStrategy` 不保存业务数据，也不判断队列真实为空还是已满。它只回答两个问题：

1. 本次 Enqueue/Dequeue 失败后，线程应该怎么等待？
2. 队列状态可能变化时，应该怎样通知等待线程？

### 1. 为什么需要等待策略

普通队列操作：

```cpp
if (!queue.Enqueue(value)) {
  // 队列已满
}

if (!queue.Dequeue(&value)) {
  // 队列为空
}
```

失败后立即返回。

等待版操作：

```cpp
queue.WaitEnqueue(value);
queue.WaitDequeue(&value);
```

内部循环：

```text
尝试操作
  -> 成功：返回
  -> 失败：WaitStrategy::EmptyWait()
  -> 醒来后重试
```

使用策略模式后，队列不需要知道业务要求忙等、让出、睡眠还是阻塞。

### 2. 原接口

```cpp
class WaitStrategy {
 public:
  virtual void NotifyOne() {}
  virtual void BreakAllWait() {}
  virtual bool EmptyWait() = 0;
  virtual ~WaitStrategy() = default;
};
```

三个接口：

| 接口 | 含义 |
| --- | --- |
| `EmptyWait()` | 当前操作失败，执行一次等待 |
| `NotifyOne()` | 状态可能变化，唤醒等待者重新检查 |
| `BreakAllWait()` | 队列关闭，要求等待者退出 |

`EmptyWait()` 名字虽然含 Empty，但生产者在队列满时也调用它。更准确的含义是“等待一次状态变化”。

返回值：

```text
true  -> 继续重试
false -> 超时、退出或不再等待
```

### 3. NotifyOne 不传递数据

生产者成功提交后：

```cpp
wait_strategy_->NotifyOne();
```

它只表示：

```text
队列状态可能变化，等待者可以醒来重新检查
```

被唤醒的消费者仍会重新执行 Dequeue，并通过 commit 判断是否真的有数据。

### 4. 五种策略

| 策略 | 失败后行为 | CPU | 延迟 | 适用场景 |
| --- | --- | --- | --- | --- |
| BusySpin | CPU 自旋提示后立即重试 | 最高 | 最低 | 极短等待、独占核心 |
| Yield | 让出调度机会后重试 | 高 | 低 | 短等待 |
| Sleep | 睡固定时间再检查 | 低 | 毫秒级 | 低频轮询 |
| Block | 条件变量阻塞，等待通知 | 最低 | 取决于通知 | 长时间等待 |
| TimeoutBlock | 阻塞等待，但有超时 | 最低 | 受超时控制 | 需要退出保护 |

### 5. BusySpinWaitStrategy

```cpp
bool EmptyWait() override {
  cpu_relax();
  return true;
}
```

外层会立刻重试队列操作。

优点：

- 最低唤醒延迟。
- 不需要条件变量。

缺点：

- 持续占用 CPU。
- 多线程争抢核心时性能会恶化。

### 6. YieldWaitStrategy

```cpp
bool EmptyWait() override {
  std::this_thread::yield();
  return true;
}
```

通知操作系统调度器，但当前线程可能马上再次被调度。

适合短等待，不适合大量线程长期空转。

### 7. SleepWaitStrategy

```cpp
bool EmptyWait() override {
  std::this_thread::sleep_for(
      std::chrono::microseconds(sleep_time_us_));
  return true;
}
```

默认 10ms。

优点：

- 实现简单。
- 不依赖 NotifyOne。
- CPU 占用低。

缺点：

- 固定唤醒延迟。
- 数据可能在睡眠中间到达，消费者仍要等睡眠结束。

当前重构把睡眠时间保存为原子变量，允许安全修改。

### 8. BlockWaitStrategy

等待时：

```cpp
std::unique_lock<std::mutex> lock(mutex_);
cv_.wait(lock, predicate);
```

生产者通知后：

```cpp
cv_.notify_all();
```

消费者醒来重新检查队列。

优点：

- 等待期间基本不占 CPU。
- 适合长时间等待。

条件变量必须配合 mutex，因为“检查条件”和“进入等待”必须避免 lost wakeup。

### 9. 原实现为什么可能丢失通知

原版：

```cpp
std::unique_lock<std::mutex> lock(mutex_);
cv_.wait(lock);
```

可能出现：

```text
消费者 Dequeue 失败
生产者 Enqueue 并 NotifyOne
消费者此时才进入 cv.wait()
```

通知早于真正等待，就会丢失。

修复方式：

```text
NotifyOne：
  锁内增加 pending_notifications_
  广播唤醒

EmptyWait：
  若已有 pending_notifications_，立即返回
  否则使用谓词等待新通知
```

这样通知发生在 wait 之前也不会丢。

### 10. 条件变量伪唤醒

条件变量允许在没有通知时醒来。

因此不能写：

```cpp
cv_.wait(lock);
// 直接认为状态已经变化
```

应使用谓词：

```cpp
cv_.wait(lock, [this] {
  return break_requested_ ||
         pending_notifications_ > 0;
});
```

伪唤醒时谓词为 false，线程继续等待。

### 11. 原接口为什么无法区分方向

队列有两种等待者：

- 消费者等待“非空”。
- 生产者等待“非满”。

原接口只有：

```cpp
NotifyOne();
```

没有参数说明方向。

若只唤醒一个线程，可能唤醒错误方向，而真正需要唤醒的线程继续睡。

当前兼容重构使用广播并记录待消费通知，减少错误唤醒造成的停滞，但会带来无效唤醒。

如果需要严格方向隔离，可以由 BoundedQueue 分别持有两个 WaitStrategy 实例，而不修改基类接口。

### 12. TimeoutBlockWaitStrategy

与 Block 类似，但调用：

```cpp
cv_.wait_for(lock, timeout, predicate);
```

结果：

- 收到通知：返回 true。
- 超时：返回 false。
- BreakAllWait：返回 false。

适合关闭流程、防止永久阻塞和业务超时。

### 13. BreakAllWait

队列关闭时：

```cpp
break_all_wait_ = true;
wait_strategy_->BreakAllWait();
```

所有等待者被唤醒，再检查退出标志。

当前重构的条件变量策略返回 false，使 WaitEnqueue/WaitDequeue 可以直接退出。

### 14. 等待策略生命周期

队列拥有策略：

```cpp
std::unique_ptr<WaitStrategy> wait_strategy_;
```

因此基类析构函数必须是虚函数：

```cpp
virtual ~WaitStrategy() = default;
```

如果通过基类指针删除派生策略而析构不是虚函数，会产生未定义行为。

策略对象还必须活得比所有等待操作更久。队列析构前应先 BreakAllWait，并等待所有工作线程退出。

### 15. 如何选择等待策略

```text
等待通常小于几微秒 -> BusySpin
等待很短但不想独占 CPU -> Yield
不需要通知、可接受轮询延迟 -> Sleep
长时间等待、有通知机制 -> Block
需要超时和退出保证 -> TimeoutBlock
```

选择等待策略本质上是权衡：

```text
延迟
  vs
CPU 占用
  vs
无效唤醒
  vs
退出可靠性
```

### 16. WaitStrategy 面试问答

#### WaitStrategy 是锁吗？

不是。它不保护共享数据，只负责操作失败后的等待与唤醒。

#### EmptyWait 为什么生产者也调用？

它的实际含义是等待状态变化；生产者队列满时也需要等待有空位。

#### NotifyOne 会传递数据吗？

不会。数据发布由 commit 等状态协议完成，通知只让等待线程醒来重新检查。

#### 条件变量为什么需要 mutex？

为了保护等待状态，并避免检查条件与进入等待之间丢失通知。

#### 为什么要放到 while 循环中？

需要处理伪唤醒、错误方向唤醒和醒来后状态再次变化。

#### BusySpin 和 Yield 的区别？

BusySpin 通常只执行 PAUSE，仍持续占用 CPU；Yield 会通知操作系统调度器，但也不保证线程真正睡眠。

#### Block 和 TimeoutBlock 的区别？

Block 可以无限等待通知；TimeoutBlock 在超时后返回 false，便于退出和错误恢复。

### 17. 30 秒总结模板

> WaitStrategy 用策略模式把队列的等待行为从生产消费逻辑中解耦。BusySpin 延迟最低但持续占 CPU，Yield 让出调度，Sleep 定期轮询，Block 使用条件变量阻塞，TimeoutBlock 在阻塞等待之外提供超时。队列操作失败后调用 EmptyWait，状态变化后调用 NotifyOne，关闭时调用 BreakAllWait。条件变量必须配合 mutex、谓词和重试循环，当前重构还通过待消费通知计数解决了通知早于 wait 的 lost wakeup 问题。
