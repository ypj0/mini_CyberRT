# mini_CyberRT

`mini_CyberRT` 是一个基于 C++20 的发布订阅通信框架。项目参考 Apollo
CyberRT 的分层设计，实现消息传输、拓扑发现、协程调度、数据缓存和组件开发
能力，并使用现代 C++ 改造协程和并发基础设施。

`C++20` · `CMake` · `Protobuf` · `Fast DDS` · `GoogleTest`

## 功能与改进

- 使用 C++20 无栈协程和 `TaskRunner` 替代 `ucontext`，支持挂起、恢复、
  协作停止和取消。
- 支持进程内、POSIX 共享内存、Fast DDS RTPS 和 HYBRID 四种传输模式。
- SHM 使用环形队列、跨进程文件锁和命名信号量实现异步唤醒。
- HYBRID 同时使用多种传输后端，接收端按发送者和序号过滤重复消息。
- 实现 NodeManager、ChannelManager、TopologyManager 和跨进程拓扑广播。
- 接收线程和业务回调解耦，回调统一在协程 worker 上执行。
- 支持 Classic、Choreography 调度，以及基于 future 的异步任务。
- 提供 CacheBuffer、ChannelBuffer、DataVisitor 和多路最新值融合。
- 使用 Protobuf 和 `message_traits` 统一消息序列化。
- ClassLoader 由对象生命周期持有动态库，避免卸载后访问失效代码。
- 提供性能事件、系统监控、消息组件和定时组件。

## 架构

![架构](note/assets/architecture-overview.svg)

```text
Publisher
  → Transmitter
  → InProcess / SHM / RTPS / HYBRID
  → Receiver
  → DataDispatcher
  → CacheBuffer / ChannelBuffer
  → DataVisitor
  → CoroutineRuntime
  → Subscriber / Component callback
```

## 模块

| 模块 | 内容 |
| --- | --- |
| `base/` | 线程池、对象池、队列、读写锁和信号槽 |
| `common/`、`config/` | 全局信息、QoS、角色属性和配置解析 |
| `transport/` | 进程内、SHM、RTPS 和 HYBRID 传输 |
| `node/` | Node、Publisher 和 Subscriber |
| `discovery/` | 拓扑管理和跨进程发现 |
| `data/`、`blocker/` | 缓存、分发、访问者和历史数据 |
| `coroutine/`、`scheduler/`、`task/` | 协程、调度器和异步任务 |
| `message/`、`proto/` | Protobuf 序列化和协议定义 |
| `component/` | 消息组件和定时组件 |
| `class_loader/`、`event/`、`sysmo/` | 动态库、性能事件和系统监控 |
| `tests/` | 单元测试和多进程集成测试 |

## 依赖

- C++20 编译器
- CMake 3.20+
- Protobuf
- Fast DDS / Fast RTPS 2.11+
- GoogleTest

项目使用 POSIX 共享内存和 `dlopen`，当前面向 Linux/POSIX 平台。

## 构建

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_TESTING=ON

cmake --build build -j
```

## 测试

```bash
ctest --test-dir build --output-on-failure --timeout 60
```

ASan/UBSan 构建：

```bash
cmake -S . -B build-asan \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_TESTING=ON \
  -DCMAKE_CXX_FLAGS='-fsanitize=address,undefined -fno-omit-frame-pointer'

cmake --build build-asan -j

ASAN_OPTIONS=detect_leaks=1 \
ctest --test-dir build-asan --output-on-failure --timeout 60
```

## 使用

```cpp
#include <chrono>
#include <memory>
#include <thread>

#include "init.h"
#include "message/raw_message.h"

int main() {
  cyber::Init("demo");

  auto node = cyber::CreateNode("demo_node");
  auto subscriber =
      node->CreateSubscriber<cyber::message::RawMessage>(
          "/demo/channel",
          [](const std::shared_ptr<cyber::message::RawMessage>& message) {
            (void)message;
          });
  auto publisher =
      node->CreatePublisher<cyber::message::RawMessage>(
          "/demo/channel");

  publisher->Publish(
      std::make_shared<cyber::message::RawMessage>("hello"));

  std::this_thread::sleep_for(std::chrono::seconds(1));

  publisher->Shutdown();
  subscriber->Shutdown();
  node.reset();
  cyber::Clear();
  return 0;
}
```

在 CMake 项目中引入：

```cmake
add_subdirectory(path/to/mini_CyberRT)

add_executable(demo main.cpp)
target_link_libraries(demo PRIVATE mini_cybert_node)
```

## 配置

框架通过 JSON 配置调度策略、线程数量和传输方式，也可以使用
`CYBER_CONFIG_PATH` 指定配置文件。

| 模式 | 说明 |
| --- | --- |
| `kIntraProcess` | 同进程直接传递消息 |
| `kShm` | 同主机跨进程共享内存通信 |
| `kRtps` | Fast DDS 跨进程、跨主机通信 |
| `kHybrid` | 组合多种后端并自动去重 |
