# CyberRT Protobuf 使用与数据流

这篇文档只讲 CyberRT 中 Protobuf 的完整数据流：

```text
消息对象
→ Protobuf 序列化
→ 字节流
→ 传输层保存或发送
→ Protobuf 反序列化
→ 消息对象
```

Node、Discovery、调度器和 Component 不在这里展开。阅读时只需要关心：数据如何定义，如何变成字节，字节如何恢复成数据。

## 1. 先看整体流程

一个 Protobuf 消息从发送到接收，会经过两个不同的层次。

第一层是 Protobuf 层：

```text
proto::Chatter 对象
→ SerializeToString / SerializeToArray
→ Protobuf 字节
→ ParseFromString / ParseFromArray
→ proto::Chatter 对象
```

第二层是传输层：

```text
Protobuf 字节
→ 放进 RTPS 消息或共享内存 Buffer
→ 发送到对端
→ 取出 Protobuf 字节
```

Protobuf 只关心对象和字节之间的转换。它不关心 Channel、QoS、发送者身份、调度器，也不关心字节最终通过 RTPS 还是共享内存发送。

![Protobuf 架构与动态解析路径](assets/protobuf-overall-architecture.svg)

架构图从左到右分成三个部分：

1. 左侧是已经编译了 `Chatter` 类的进程。`.proto` 经 `protoc` 生成 C++ 类，普通消息沿着“消息对象 → Protobuf 字节 → 恢复后的对象”流转。生成类还能通过 `descriptor()` 取得自己的 Descriptor。
2. 中间表示类型描述的传递。程序调用 `GetDescriptorString` 把 Descriptor 序列化，再和消息类型名一起放入 `RoleAttributes`、Record 文件或其他传递通道。
3. 右侧是不知道具体 C++ 类的动态工具。工具把类型名和 Descriptor 注册到 `ProtobufFactory`，再通过 `DescriptorPool` 和 `DynamicMessageFactory` 创建 `DynamicMessage`，最后解析 Protobuf 字节并按字段读取。

左侧到中间的虚线表示“生成类取得 Descriptor”，不属于业务消息的序列化路径。中间到右侧的箭头表示类型名、Descriptor 和字节流被传给动态工具。普通 C++ 收发不需要经过中间和右侧，它直接使用生成类完成序列化和反序列化。

## 2. 用 `.proto` 定义消息

CyberRT 源码中使用了一个具体的测试消息，位于 `cyber/proto/unit_test.proto`。

```protobuf
syntax = "proto2";

package apollo.cyber.proto;

message Chatter {
  optional uint64 timestamp = 1;
  optional uint64 lidar_timestamp = 2;
  optional uint64 seq = 3;
  optional bytes content = 4;
}
```

这段定义包含几个关键信息：

- `package` 会进入 C++ 命名空间，生成 `apollo::cyber::proto`。
- `message Chatter` 会生成一个 C++ 类 `apollo::cyber::proto::Chatter`。
- 每个字段后面的数字是字段编号，例如 `timestamp = 1`。
- 字段类型决定编码方式，例如 `uint64` 使用变长整数编码，`bytes` 使用长度加内容。
- 字段编号进入序列化后的字节流，字段名通常不进入字节流。

生成的 C++ 类会包含字段访问函数：

```cpp
proto::Chatter message;

message.set_timestamp(12345);
message.set_seq(1);
message.set_content("chatter msg");

uint64_t timestamp = message.timestamp();
const std::string& content = message.content();
```

`protoc` 还会为生成类提供序列化方法：

- `SerializeToString`
- `SerializeToArray`
- `ParseFromString`
- `ParseFromArray`
- `ByteSizeLong`
- `descriptor`

这些方法是 CyberRT 接入 Protobuf 的接口基础。

## 3. CyberRT 为什么还有一层 `message_traits`

CyberRT 的传输层是模板。模板参数在编译时确定，可能是 Protobuf 消息、`RawMessage` 或其他自定义类型。

### 3.1 模板参数为什么可以是不同消息类型

传输类的基本形式是：

```cpp
template <typename M>
class RtpsTransmitter : public Transmitter<M>;
```

当业务写出：

```cpp
Publisher<proto::Chatter>
Publisher<message::RawMessage>
```

编译器会分别生成不同的模板实例：

```text
RtpsTransmitter<proto::Chatter>
RtpsTransmitter<message::RawMessage>
```

一个发送端实例在创建后，消息类型 `M` 就固定了。它在运行过程中不会从 `Chatter` 变成 `RawMessage`。不同 Channel 或不同 Publisher 可以使用不同的 `M`。

模板只解除了“传输类必须写死某个消息类”的限制。`M` 仍然需要提供序列化和大小计算方法。

### 3.2 RawMessage 是做什么的

`RawMessage` 用于携带一段已经编码好的原始字节。

它内部保存：

```cpp
struct RawMessage {
    std::string message;
    uint64_t timestamp;
};
```

它的序列化和反序列化过程只是复制字节：

```text
SerializeToArray：
将 message 中的字节复制到 Buffer

ParseFromArray：
将收到的字节保存到 message
```

`RawMessage` 不理解字段，也不检查业务结构。接收方拿到 `RawMessage` 后，需要自己知道这些字节代表什么。

它适合下面的情况：

- 上层已经完成编码，希望直接通过 CyberRT 发送。
- 数据是不透明的二进制块。
- 不需要 Protobuf，也不希望增加消息生成代码。

`RawMessage` 的类型名固定为 `apollo.cyber.message.RawMessage`。它通过同名方法接入 CyberRT 的通用序列化接口。

### 3.3 传输层是否还会携带其他信息

会。传输层中通常有两类内容：

```text
业务数据：
Protobuf 字节、RawMessage 内容、自定义类型序列化结果

传输信息：
Channel、发送者 ID、序号、时间、QoS、消息类型等
```

RTPS 路径中，业务消息会保存到 `UnderlayMessage.data`。`UnderlayMessage` 还包含时间、序号和类型信息。发送者 ID 和序号也会通过 RTPS 的 `WriteParams` 传递。

SHM 路径中，Protobuf 字节写入共享内存 Buffer，`MessageInfo` 单独写在业务字节后面。通知信息还会携带 `channel_id` 和 `block_index`。

所以传输层传递的内容不只有 Protobuf 字节。业务数据和传输元数据处于不同层次。

### 3.4 message_traits 统一了什么接口

不同消息类型的序列化方法可能不同。

Protobuf 生成类提供：

```text
SerializeToString
ParseFromString
SerializeToArray
ParseFromArray
ByteSizeLong
descriptor
```

`RawMessage` 也实现同名方法，但内部只是复制字符串。

如果不做统一，每个传输类都要自己判断类型：

```cpp
if constexpr (是 Protobuf) {
    msg.SerializeToString(...);
} else if constexpr (是 RawMessage) {
    ...
}
```

CyberRT 选择把这些差异放进 `message_traits`。传输层统一调用：

```cpp
message::SerializeToString(message, &bytes);
message::SerializeToArray(message, buffer, size);
message::ParseFromString(bytes, &message);
message::ParseFromArray(buffer, size, &message);
message::ByteSize(message);
```

以 Protobuf 为例，`message_traits` 最终会调用生成类自己的方法：

```text
message::SerializeToString(msg, &bytes)
→ msg.SerializeToString(&bytes)

message::ParseFromString(bytes, &msg)
→ msg.ParseFromString(bytes)

message::ByteSize(msg)
→ msg.ByteSizeLong()
```

这就是“模板负责延迟绑定消息类型，traits 负责统一各种类型的方法”。

Protobuf 专用的类型信息放在 `cyber/message/protobuf_traits.h`：

```cpp
MessageType<proto::Chatter>()
```

它的结果是：

```text
apollo.cyber.proto.Chatter
```

这个类型名来自消息的 Descriptor，不是从字节流里读出来的。

### 3.5 traits 技巧在 C++ 中怎么使用

CyberRT 在 `cyber/base/macros.h` 中定义了一个检测宏：

```cpp
#define DEFINE_TYPE_TRAIT(name, func)                     \
  template <typename T>                                   \
  struct name {                                           \
    template <typename Class>                             \
    static constexpr bool Test(decltype(&Class::func)*) { \
      return true;                                        \
    }                                                     \
    template <typename>                                   \
    static constexpr bool Test(...) {                     \
      return false;                                       \
    }                                                     \
    static constexpr bool value = Test<T>(nullptr);       \
  };
```

它利用 `decltype(&Class::func)` 检测类型是否具有成员方法。

例如：

```cpp
DEFINE_TYPE_TRAIT(HasSerializeToString, SerializeToString)
```

如果 `T` 有 `SerializeToString`，`HasSerializeToString<T>::value` 就是 `true`；没有时就是 `false`。判断发生在编译期。

再配合 `std::enable_if` 选择函数：

```cpp
template <typename T>
typename std::enable_if<
    HasSerializeToString<T>::value, bool>::type
SerializeToString(const T& message, std::string* str) {
    return message.SerializeToString(str);
}

template <typename T>
typename std::enable_if<
    !HasSerializeToString<T>::value, bool>::type
SerializeToString(const T& message, std::string* str) {
    return false;
}
```

调用者仍然使用同一个函数名：

```cpp
message::SerializeToString(protobuf_msg, &bytes);
message::SerializeToString(raw_msg, &bytes);
```

编译器根据 `T` 的能力选择正确重载，没有运行时的类型判断。

### 3.6 traits 的优势和代价

traits 的优势是：

- 传输层不需要写死消息类型。
- 新类型只要实现约定方法，就能接入现有模板。
- 不需要虚函数和 RTTI 分派，类型判断在编译期完成。
- 可以按能力逐项检测，例如是否支持 `SerializeToString`、`ParseFromArray` 和 `descriptor`。
- 传输层、序列化逻辑和消息类之间的依赖更少。

代价是：

- 模板报错通常比较长，排查不如普通函数直观。
- 类型必须严格实现约定方法。
- 如果缺少某个方法，当前部分实现会通过返回 `false` 在运行期暴露问题。
- 自定义 traits 和 SFINAE 会提高阅读门槛。

C++20 可以用 `concept` 和 `requires` 更直接地表达这类约束。CyberRT 使用较早的 C++ 标准，因此采用 SFINAE 加类型特征的实现方式。

## 4. 从消息对象到字节流

构造消息并序列化：

```cpp
auto message = std::make_shared<proto::Chatter>();
message->set_timestamp(12345);
message->set_seq(1);
message->set_content("chatter msg");

std::string bytes;
bool ok = apollo::cyber::message::SerializeToString(*message, &bytes);
```

执行完成后，`bytes` 中只有 Protobuf 字段编码，没有 Channel、发送者 ID 和 QoS。

在测试代码中，`UnitTest` 消息的两个字符串字段序列化结果如下：

```text
class_name = "MessageTraits"
case_name  = "serialize_to_string"
```

实际字节可以写成：

```text
0A 0D 4D 65 73 73 61 67 65 54 72 61 69 74 73
12 13 73 65 72 69 61 6C 69 7A 65 5F 74 6F 5F 73 74 72 69 6E 67
```

含义如下：

```text
0A       字段 1，wire type 2，表示长度分隔类型
0D       后面的字符串长度为 13
...      "MessageTraits"

12       字段 2，wire type 2
13       后面的字符串长度为 19
...      "serialize_to_string"
```

Protobuf 不把 `class_name` 这个字段名写进字节流，而是使用字段编号 `1`。解析端根据生成的代码，把字段编号 `1` 映射到 `class_name`。

## 5. CyberRT 中两种 Protobuf 序列化 API

### 5.1 序列化到连续内存

```cpp
int size = message::ByteSize(msg);
char* buffer = new char[size];
message::SerializeToArray(msg, buffer, size);
```

共享内存发送端使用这种方式。它先得到消息大小，申请一块可写共享内存，然后直接把 Protobuf 字节写入 Buffer。

### 5.2 序列化到 `std::string`

```cpp
std::string bytes;
message::SerializeToString(msg, &bytes);
```

RTPS 发送端使用这种方式。得到的字符串只是装 Protobuf 字节的容器，并不代表消息内容一定是文本。

## 6. RTPS 路径：Protobuf 字节放进 `UnderlayMessage`

CyberRT 的 RTPS 发送代码位于 `cyber/transport/transmitter/rtps_transmitter.h`。

核心过程是：

```cpp
UnderlayMessage m;
message::SerializeToString(msg, &m.data());

publisher_->write(&m, wparams);
```

完整过程如下：

```text
proto::Chatter 对象
→ Proto SerializeToString
→ 保存到 UnderlayMessage.data
→ Fast RTPS 通过 Fast CDR 序列化 UnderlayMessage
→ RTPS 网络发送
```

`UnderlayMessage` 是一个传给 Fast RTPS 的通用包装，主要字段包括：

```text
timestamp
seq
data
datatype
```

其中 `data` 才保存业务消息的 Protobuf 字节。

CyberRT 的 Topic 配置把数据类型统一设置为：

```text
topicDataType = "UnderlayMessage"
```

因此 Fast DDS 不需要知道 `proto::Chatter`。它只需要知道如何用 Fast CDR 序列化 `UnderlayMessage`。

这也是 RTPS 路径中的两层编码：

```text
第一层：Chatter → Protobuf 字节
第二层：UnderlayMessage → Fast CDR 字节
```

第一层属于业务消息格式，第二层属于传输包装格式。

## 7. RTPS 接收后如何恢复消息对象

Fast RTPS 收到数据后，先恢复成 `UnderlayMessage`。接收回调从里面取出 `m.data()`：

```cpp
std::shared_ptr<std::string> msg_str =
    std::make_shared<std::string>(m.data());
```

然后调用 Dispatcher。

Dispatcher 在注册回调时已经知道消息类型 `MessageT`。以 `proto::Chatter` 为例，注册时模板参数就是 `proto::Chatter`。

接收适配逻辑做三件事：

```cpp
auto msg = std::make_shared<MessageT>();
message::ParseFromString(*msg_str, msg.get());
listener(msg, msg_info);
```

换成具体类型就是：

```cpp
auto msg = std::make_shared<proto::Chatter>();
message::ParseFromString(bytes, msg.get());
listener(msg, msg_info);
```

最终接收者拿到的已经不是字节，而是完整的 `std::shared_ptr<proto::Chatter>`。

## 8. SHM 路径：直接序列化到共享内存

共享内存发送端位于 `cyber/transport/transmitter/shm_transmitter.h`。

过程如下：

```cpp
std::size_t msg_size = message::ByteSize(msg);
segment_->AcquireBlockToWrite(msg_size, &block);
message::SerializeToArray(msg, block.buf, msg_size);
```

Protobuf 字节直接写入共享内存 Buffer。消息长度记录在 Block 中，消息附加信息 `MessageInfo` 写在业务消息后面。

这条路径不使用 `UnderlayMessage`，也不使用 Fast CDR。

接收端从共享内存取出 Buffer 后执行：

```cpp
auto msg = std::make_shared<proto::Chatter>();
message::ParseFromArray(
    block.buf,
    block.msg_size,
    msg.get());
```

两条传输路径对比如下：

```text
RTPS：
Chatter → Protobuf 字节 → UnderlayMessage → Fast CDR → 网络
接收时反向恢复

SHM：
Chatter → Protobuf 字节 → 共享内存 Buffer
接收时直接从 Buffer 解析
```

Protobuf 层没有变化，变化的只是字节放在哪里、怎样送到对端。

![Protobuf 通信架构](assets/protobuf-communication-architecture.svg)

## 9. 消息类型和 Descriptor 放在哪里

### 9.1 生成类、消息对象和 Descriptor

`.proto` 经过 `protoc` 后，会生成 C++ 消息类，同时生成描述消息结构的数据。它们承担不同的职责。

以 `Chatter` 为例：

```protobuf
message Chatter {
  optional uint64 timestamp = 1;
  optional uint64 seq = 2;
  optional bytes content = 3;
}
```

三个对象分别是：

| 对象 | 保存什么 | 主要作用 |
| --- | --- | --- |
| `proto::Chatter` 对象 | 当前消息的字段值 | 保存业务数据 |
| 生成的 `Chatter` 类 | 字段读写方法、序列化方法、`descriptor()` | 创建和操作消息对象 |
| `Descriptor` | 消息名、字段名、字段编号、字段类型 | 描述消息结构 |

生成类中会有：

```cpp
proto::Chatter message;
message.set_timestamp(12345);
message.set_seq(1);
message.set_content("chatter msg");
```

生成类也能取得它对应的 Descriptor：

```cpp
const google::protobuf::Descriptor* desc =
    proto::Chatter::descriptor();
```

图中的 `descriptor() 返回 Descriptor*` 表达的就是这一步。它返回一个指向消息结构描述的指针，不返回 `Chatter` 消息对象，也不返回序列化字节。

这条关系属于类型元数据。普通通信路径在运行时直接创建 `proto::Chatter` 并调用序列化、反序列化方法，不需要通过 `descriptor()` 解析每条消息。

通过 Descriptor 可以描述结构，但不能直接保存某一条消息的字段值：

```cpp
desc->full_name();        // apollo.cyber.proto.Chatter
desc->field(0)->name();   // timestamp
desc->field(0)->number(); // 1
desc->field(0)->type();   // TYPE_UINT64
```

因此，生成类负责“创建和操作对象”，消息对象负责“保存这一条数据”，Descriptor 负责“说明这种消息有哪些字段”。

Descriptor 不是手写文件。它和生成类一起由 `protoc` 生成，并通过生成类的 `descriptor()` 暴露出来。CyberRT 再把它序列化为 `proto_desc`，放进角色属性和 record 文件。

### 9.2 Protobuf 字节为什么不带 Descriptor

Protobuf 的普通业务字节中不包含完整的消息类型名。

例如 `Chatter` 的字节只包含字段编号 `1`、`2`、`3`、`4` 和对应值，不会自动写明：

```text
apollo.cyber.proto.Chatter
```

CyberRT 通过 `MessageType<MessageT>()` 获取完整类型名，再把它放进角色属性中的 `message_type`。

源码中还会调用：

```cpp
message::GetDescriptorString<MessageT>(
    attr->message_type(),
    &proto_desc);
```

Descriptor 描述整个 `.proto` 文件的结构，包括消息名、字段名、字段编号、字段类型和依赖关系。

普通 Publisher 和 Subscriber 在编译时已经知道 `MessageT`。接收端可以直接创建 `proto::Chatter` 并调用 `ParseFromString`，不需要在每次解析时查询 Descriptor。

动态工具在编译时可能不知道具体 C++ 类。它只有消息类型名和字节，所以需要通过 Descriptor 知道字段定义。`ProtobufFactory` 可以：

- 注册 Descriptor。
- 根据完整类型名创建动态消息。
- 在工具或录制回放中，根据类型名解析消息。

普通传输路径依赖编译期模板 `MessageT`。动态工具依赖 Descriptor，在不知道 C++ 具体类的情况下创建 `DynamicMessage`。

### 9.3 Record 和动态解析为什么要用 Descriptor

Record 工具用于记录和回放通信数据。它不是通信主流程的一部分，主要订阅 Channel，把消息保存到 record 文件中，再在需要时读出来。

record 文件除了 Protobuf 字节，还会保存消息类型、Descriptor、时间戳和序号等信息。解析时，RecordReader 根据类型名找到 Descriptor，再创建消息并调用 `ParseFromString`。

录制和回放流程可以简化成：

```text
RecordWriter：
Channel 收到 Message
→ 保存消息类型和 Descriptor
→ 保存时间戳、序号和 Protobuf 字节
→ 写入 record 文件

RecordReader：
读取 record 文件
→ 根据消息类型和 Descriptor 创建 Message
→ ParseFromString
→ 显示消息或重新发布到 Channel
```

Descriptor 主要解决“只知道类型名和字节，不知道具体 C++ 类”的问题。常见场景如下：

| 场景 | 是否知道具体 C++ 类 | Descriptor 的作用 |
| --- | --- | --- |
| 普通 Publisher/Subscriber | 知道，模板参数是 `MessageT` | 通常不参与单次反序列化 |
| Record 回放 | 可能只知道消息类型名 | 找到结构，创建消息并解析 |
| CyberMonitor 等查看工具 | 不一定知道 | 按字段名和类型展示内容 |
| Python 或其他语言 | 使用 Python 生成类或动态消息 | 共享同一份 `.proto` 结构 |
| 动态加载新 `.proto` | 编译时不知道 | 注册 Descriptor，通过动态消息访问字段 |

“不重新编译主程序就加载新消息”主要面向通用工具。工具的运行时已经包含 `DescriptorPool` 和 `DynamicMessage`，可以直接按 Descriptor 创建消息。

普通 C++ 业务组件仍然需要生成 C++ 类并重新编译，才能直接使用新字段的 get/set 方法。

## 10. 完整流程示例

### 发送端

```cpp
auto msg = std::make_shared<proto::Chatter>();
msg->set_timestamp(12345);
msg->set_seq(1);
msg->set_content("chatter msg");

std::string bytes;
if (!message::SerializeToString(*msg, &bytes)) {
    return;
}

// RTPS：
// 把 bytes 放进 UnderlayMessage.data，再交给 Fast RTPS。

// SHM：
// 把 bytes 写进共享内存 Buffer。
```

### 接收端

```cpp
auto msg = std::make_shared<proto::Chatter>();
if (!message::ParseFromString(bytes, msg.get())) {
    return;
}

uint64_t timestamp = msg->timestamp();
uint64_t seq = msg->seq();
const std::string& content = msg->content();
```

最终结果：

```text
发送前：
msg->timestamp() == 12345
msg->seq() == 1
msg->content() == "chatter msg"

接收后：
received->timestamp() == 12345
received->seq() == 1
received->content() == "chatter msg"
```

## 11. 读取 CyberRT 源码时的顺序

只沿着 Protobuf 数据流阅读，可以按下面顺序看：

```text
cyber/proto/unit_test.proto
cyber/message/protobuf_traits.h
cyber/message/message_traits.h
cyber/message/message_traits_test.cc
cyber/transport/transmitter/rtps_transmitter.h
cyber/transport/rtps/underlay_message.h
cyber/transport/rtps/underlay_message.cc
cyber/transport/rtps/sub_listener.cc
cyber/transport/dispatcher/rtps_dispatcher.h
cyber/transport/transmitter/shm_transmitter.h
cyber/transport/dispatcher/shm_dispatcher.h
```

阅读时反复问自己一个问题：

```text
当前变量是消息对象，还是 Protobuf 字节，还是传输包装？
```

如果这个边界一直清楚，就不会把业务序列化、通信元数据和传输协议混在一起。

## 12. 数据流总结

CyberRT 中的 Protobuf 使用过程可以压缩成一句话：

> 业务类通过 `protoc` 从 `.proto` 生成；发送端调用生成类的 `SerializeToString` 或 `SerializeToArray` 得到字节；RTPS 将字节放进 `UnderlayMessage`，SHM 将字节直接写入 Buffer；接收端再用 `ParseFromString` 或 `ParseFromArray` 构造 `MessageT` 对象。

Protobuf 负责对象和字节之间的转换。Channel、Topic、QoS 和调度系统负责字节之外的通信管理。

## 13. 面试可能的问题与回答

### Q1：项目中是怎么使用 Protobuf 的？

以 CyberRT 为例，业务消息先在 `.proto` 中定义，再由 `protoc` 生成 C++ 消息类。发布端填好字段后调用生成类的序列化方法得到字节流，接收端再用 `ParseFromString` 或 `ParseFromArray` 恢复消息对象。

如果面试官问的是当前 CMW 源码，要如实说明 CMW 目前使用的是自研 `DataStream`。Protobuf 是参考 CyberRT 后可以接入的生产方案，不能说成已经实现。

### Q2：整套数据流程是什么样的？

先把消息对象转成 Protobuf 字节，再交给传输层。RTPS 会把字节放进 `UnderlayMessage` 后发送，SHM 会直接把字节写入共享内存。接收端取出字节，通过 `ParseFromString` 或 `ParseFromArray` 恢复成 `MessageT`，最后传给业务回调。

### Q3：为什么选择 Protobuf？

Protobuf 有消息 schema、字段编号、生成代码、跨语言支持和 Descriptor。它还能按字段编号兼容结构升级，更适合 CyberRT 这种消息类型多、工具体系完整的系统。

### Q4：为什么不直接把 C++ 对象内存发送出去？

C++ 对象里可能有指针、`std::string` 和 `std::vector`，不同进程也不保证使用相同的 ABI。对象内部还有内存对齐和填充字节。直接复制对象内存，接收端无法稳定恢复。

Protobuf 只传输声明过的字段，并约定固定的线格式。

### Q5：为什么要增加 `message_traits` 这一层？

传输层只关心“是否有大小、能否序列化、能否反序列化”，不应该绑定某个具体消息类。`message_traits` 为 Protobuf、RawMessage 和自定义类型提供统一接口，使 Transport 可以用同一套模板代码处理它们。

### Q6：RTPS 为什么还要包一层 `UnderlayMessage`？

Fast DDS 需要知道 Topic 的数据类型。CyberRT 不想为每个业务消息生成 DDS 类型，所以统一使用 `UnderlayMessage`。业务 Protobuf 字节放在它的 `data` 字段中，Fast DDS 只负责序列化这个固定包装。

### Q7：这样会不会有两层序列化？

会有。第一层是业务对象转成 Protobuf 字节，第二层是 `UnderlayMessage` 通过 Fast CDR 编码成 RTPS 载荷。

这样做的代价是多一层包装，收益是传输层和业务消息类型解耦。SHM 路径不需要第二层，直接把 Protobuf 字节写入缓存。

### Q8：接收端怎么知道该解析成哪个消息类型？

普通发布订阅使用模板参数 `MessageT`，注册回调时已经确定了类型，所以 Dispatcher 直接创建对应对象并调用 `ParseFromString`。

Protobuf 字节本身不包含完整的 C++ 类型名。消息类型名和 Descriptor 放在 CyberRT 的角色属性和消息描述信息中，供发现、记录和工具使用。

### Q9：Descriptor 和 `ProtobufFactory` 有什么用？

Descriptor 描述消息有哪些字段、字段编号和类型。普通业务传输可以依赖编译期类型，动态工具则可能只知道类型名，不知道具体 C++ 类。

`ProtobufFactory` 可以注册 Descriptor，并根据类型名创建动态消息，适合录制回放、调试工具和跨语言处理。

### Q10：增加一个消息字段时应该注意什么？

新增字段时使用新的字段编号，旧字段编号不能复用，也不要随意删除。旧解析端会忽略不认识的字段，新解析端可以为新增字段设置默认值。

Protobuf 的兼容性依赖字段编号，不依赖字段声明的物理顺序。

### Q11：Protobuf 的性能瓶颈主要在哪里？

主要开销来自消息对象构造、序列化时的扩容和复制，以及接收端的反序列化。RTPS 路径还会增加一层 `UnderlayMessage` 包装。

可以复用消息对象、提前计算大小、减少临时字符串。对需要零拷贝的大消息，可以评估 FlatBuffers 或固定布局共享内存。

### Q12：为什么不用 DDS IDL + Fast CDR？

CyberRT 的消息生态已经围绕 Protobuf，业务消息、工具和记录都使用 `.proto`。如果再用 DDS IDL，就要为同一份消息维护两套 schema 和两套生成代码。

CyberRT 只把 Fast RTPS 当作底层网络通道，发现、Channel 和 QoS 都由自己管理。用统一的 `UnderlayMessage` 可以避免耦合完整的 DDS 类型模型。

如果项目本身就是一个标准 DDS 系统，希望直接使用 DDS QoS、类型匹配和 Loaned Sample，那么 DDS IDL + Fast CDR 会更自然。

### Q13：为什么不使用 MessagePack 或继续使用自定义 `DataStream`？

MessagePack 和 `DataStream` 都更轻，适合结构简单的小型控制消息。它们缺少 Protobuf 这种完整的 Descriptor、字段编号和跨语言工具链。

对主要业务消息，Protobuf 的 schema 管理和兼容升级更重要。对简单内部消息，继续使用轻量编码也合理，可以按消息类型分别选择 codec。

### Q14：这部分设计体现了什么架构思想？

核心是把消息定义、序列化、传输和调度分开。业务层只面对消息对象，传输层只面对字节，接收端恢复消息后再交给业务回调。

这样替换序列化方案或传输后端时，其他层不需要跟着修改。Protobuf 只是其中一个可替换的序列化实现。

### Q15：Record 工具和 Descriptor 是什么关系？

Record 文件保存的是消息字节、类型名、Descriptor 和必要的时间信息。回放工具可能没有对应的 C++ 消息类，所以要根据类型名和 Descriptor 创建动态消息，再反序列化字节。

正常 C++ 收发依赖模板类型 `MessageT`。Record、监控和调试工具依赖 Descriptor，适应未知类型或动态类型。
