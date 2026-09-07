# 信号槽入门：从具体场景理解 Signal 和 Slot

本文不涉及 CyberRT 后续组件。只讨论信号槽本身要解决的问题，以及它怎样运行。

## 1. 没有信号槽时怎样通知多个模块

假设一个按钮被点击后需要通知三个模块：

- 日志模块记录点击坐标。
- 统计模块增加点击次数。
- 声音模块播放点击音效。

直接调用可以写成：

```cpp
void OnButtonClick(int x, int y) {
  logger.OnClick(x, y);
  statistics.OnClick(x, y);
  sound.OnClick(x, y);
}
```

这种写法有三个明显耦合：

1. 按钮代码必须知道所有接收者。
2. 每新增一个接收者，都要修改按钮代码。
3. 接收者销毁或停用时，按钮必须知道如何停止调用它。

如果按钮只负责产生事件，接收者自己注册和取消注册，代码结构会变成：

```text
按钮产生 Clicked 事件
  -> 日志模块提前注册回调
  -> 统计模块提前注册回调
  -> 声音模块提前注册回调

按钮触发 Clicked
  -> 所有已注册回调被调用
```

这就是信号槽解决的主要问题。

## 2. 信号槽的三个基本动作

### 注册

接收者把自己的回调交给事件源保存：

```cpp
auto connection = button.Clicked.Connect(OnClickLogger);
```

### 触发

事件源调用所有已注册回调：

```cpp
button.Clicked(100, 200);
```

### 断开

接收者不再需要事件时取消注册：

```cpp
connection.Disconnect();
```

三个概念：

```text
Signal
    保存回调列表并产生事件

Slot
    一次回调注册

Connection
    注册后返回的句柄，用于查询或断开
```

## 3. 具体例子：按钮点击

定义一个按钮事件类型：

```cpp
Signal<int, int> Clicked;
```

它表示：

```text
触发时携带两个 int 参数
```

日志模块注册：

```cpp
auto log_connection = Clicked.Connect(
    [](int x, int y) {
      Log("button clicked at ", x, ", ", y);
    });
```

统计模块注册：

```cpp
int click_count = 0;

auto count_connection = Clicked.Connect(
    [&click_count](int x, int y) {
      ++click_count;
    });
```

声音模块注册：

```cpp
auto sound_connection = Clicked.Connect(
    [](int x, int y) {
      PlayClickSound();
    });
```

按钮处理点击事件：

```cpp
void HandleMouseClick(int x, int y) {
  Clicked(x, y);
}
```

一次调用：

```cpp
HandleMouseClick(100, 200);
```

三个回调全部执行：

```text
日志回调
统计回调
声音回调
```

按钮代码不需要知道日志、统计和声音模块的具体类型。

## 4. 为什么一次触发会调用多个槽

Signal 内部保存一个回调列表。简化结构：

```cpp
template <typename... Args>
class Signal {
 public:
  void Connect(Callback callback);
  void operator()(Args... args);

 private:
  std::vector<Callback> callbacks_;
};
```

注册后：

```text
callbacks_ = [
  日志回调,
  统计回调,
  声音回调
]
```

触发：

```cpp
for (auto& callback : callbacks_) {
  callback(args...);
}
```

三个回调都接收同一组参数。

## 5. Signal 为什么需要保存 std::function

不同模块的回调可能来自：

- 普通函数。
- Lambda。
- 类的成员函数。
- 带捕获状态的函数对象。

这些都通过：

```cpp
std::function<void(Args...)>
```

保存成统一的可调用接口。

例如：

```cpp
void LogClick(int x, int y);
```

可以注册：

```cpp
Clicked.Connect(LogClick);
```

Lambda 也可以注册：

```cpp
Clicked.Connect(
    [&statistics](int x, int y) {
      statistics.Record(x, y);
    });
```

Signal 只要求回调可以转换为：

```cpp
void(int, int)
```

## 6. Connection 为什么需要返回

同一个按钮可能注册多个回调，接收者需要能够只取消自己的回调。

例如：

```cpp
auto logger_connection =
    Clicked.Connect(OnClickLogger);

auto sound_connection =
    Clicked.Connect(OnClickSound);
```

后来只需要停止声音回调：

```cpp
sound_connection.Disconnect();
```

再次触发：

```cpp
Clicked(50, 60);
```

执行结果：

```text
日志回调继续执行
声音回调不再执行
```

Connection 用来标识“这一次 Connect 产生的具体注册”。

## 7. 同一个回调注册两次

执行：

```cpp
auto first = Clicked.Connect(OnClickLogger);
auto second = Clicked.Connect(OnClickLogger);
```

会得到两次独立注册。

一次触发会调用日志函数两次。

断开：

```cpp
first.Disconnect();
```

只断开第一次注册，第二次仍然有效。

## 8. Connection 不是回调本身

Connection 不执行业务逻辑。

它只保存：

```text
这次注册对应哪个槽
这个槽属于哪个 Signal
```

它提供：

```cpp
connection.IsConnected();
connection.Disconnect();
```

业务逻辑仍然在槽回调中。

## 9. 具体例子：温度传感器

有一个温度传感器，每次读取温度后通知多个模块：

```cpp
Signal<double> TemperatureChanged;
```

显示模块：

```cpp
auto display_connection =
    TemperatureChanged.Connect(
        [](double temperature) {
          DisplayTemperature(temperature);
        });
```

日志模块：

```cpp
auto log_connection =
    TemperatureChanged.Connect(
        [](double temperature) {
          AppendTemperatureToFile(temperature);
        });
```

报警模块：

```cpp
auto alarm_connection =
    TemperatureChanged.Connect(
        [](double temperature) {
          if (temperature > 80.0) {
            RaiseHighTemperatureAlarm();
          }
        });
```

传感器触发：

```cpp
void OnTemperatureSample(double temperature) {
  TemperatureChanged(temperature);
}
```

调用：

```cpp
OnTemperatureSample(72.5);
```

三个槽收到同一个温度值：

```text
显示模块收到 72.5
日志模块收到 72.5
报警模块收到 72.5
```

## 10. 信号参数如何传递

Signal 的模板参数就是触发参数：

```cpp
Signal<double, int>
```

表示：

```cpp
std::function<void(double, int)>
```

触发：

```cpp
TemperatureChanged(72.5, sensor_id);
```

每个槽接收：

```cpp
[](double temperature, int id) {
  // ...
}
```

参数数量必须一致。

## 11. 大对象可以使用引用参数

如果每次事件都携带一个大消息对象，可以定义：

```cpp
Signal<const Image&> ImageReady;
```

对应：

```cpp
std::function<void(const Image&)>
```

注册：

```cpp
auto connection =
    ImageReady.Connect(
        [](const Image& image) {
          ProcessImage(image);
        });
```

这里不会因为 Signal 本身而复制 Image 对象。

引用对象的有效期限必须覆盖触发和回调执行时间。

## 12. 信号槽调用是同步的

执行：

```cpp
TemperatureChanged(72.5);
```

Signal 会直接逐个调用当前槽：

```text
调用显示回调
调用日志回调
调用报警回调
所有回调返回后，TemperatureChanged 才返回
```

信号槽机制本身不会自动：

- 创建线程。
- 放入队列。
- 异步执行回调。
- 保证回调在不同线程运行。

默认情况下，回调在当前触发线程中同步执行。

如果某个回调执行 100 毫秒，触发调用也会相应等待。

## 13. 信号槽不是事件队列

事件队列通常在入队后由其他线程取出处理：

```text
事件入队
  -> 消费者线程取出
  -> 执行处理
```

信号槽直接调用已注册回调：

```text
Signal 触发
  -> 当前线程调用槽
```

因此：

```text
Signal 负责回调广播
Queue 负责事件排队和跨线程传递
```

两者可以组合使用，但不是同一个机制。

## 14. 回调执行顺序

如果按以下顺序注册：

```cpp
Signal<int> value_changed;

auto first = value_changed.Connect(FirstHandler);
auto second = value_changed.Connect(SecondHandler);
auto third = value_changed.Connect(ThirdHandler);
```

一次触发通常按注册顺序执行：

```text
FirstHandler
SecondHandler
ThirdHandler
```

## 15. 断开后再次触发

注册两个槽：

```cpp
auto logger = ValueChanged.Connect(LogValue);
auto display = ValueChanged.Connect(UpdateDisplay);
```

状态：

```text
槽列表 = [LogValue, UpdateDisplay]
```

断开 display：

```cpp
display.Disconnect();
```

再次触发：

```text
槽列表中的 UpdateDisplay 处于断开状态
触发时跳过它
```

具体实现可能立即从列表删除，也可能先标记断开，之后清理。

## 16. 触发过程中注册新槽

假设触发开始时的槽列表是：

```text
[slot1, slot2]
```

slot1 执行期间又注册 slot3：

```text
slot列表变为 [slot1, slot2, slot3]
```

当前触发通常是基于开始时的列表处理，因此：

```text
slot1 执行
slot2 执行
slot3 不参与本次触发
```

slot3 会在下一次触发时参与。

## 17. 触发过程中断开槽

假设本次触发将执行：

```text
[slot1, slot2, slot3]
```

slot1 的回调断开 slot3。

当执行到 slot3 时，Slot 的 connected 状态已经为 false，因此跳过 slot3。

如果 slot2 已经正在执行，断开 slot2 不会撤销已经开始的函数调用。

## 18. 回调捕获对象时必须检查生命周期

Lambda 捕获引用：

```cpp
Logger logger;

auto connection =
    ButtonClicked.Connect(
        [&logger](int x, int y) {
          logger.Record(x, y);
        });
```

必须保证：

```text
logger 的生命周期覆盖所有 ButtonClicked 触发时间
```

如果 logger 先销毁，后续触发会访问无效对象。

捕获 shared_ptr 可以延长对象生命周期：

```cpp
auto logger = std::make_shared<Logger>();

auto connection =
    ButtonClicked.Connect(
        [logger](int x, int y) {
          logger->Record(x, y);
        });
```

此时 Lambda 持有 Logger 的 shared_ptr。

## 19. 信号对象本身的生命周期

Connection 必须与对应 Signal 配合使用。

如果 Signal 已经销毁，再通过旧 Connection 执行断开操作，会访问无效的 Signal。

因此使用关系必须满足：

```text
Signal 生命周期覆盖 Connection 的断开操作
```

Signal 自身的析构流程通常会断开并清空其所有槽。

## 20. 信号槽解决的问题

适合使用信号槽的场景：

- 一个事件需要通知多个接收者。
- 发送方不应该依赖接收方类型。
- 接收者可以在运行期间加入或退出。
- 希望把“事件产生”和“事件处理”解耦。
- 多个观察模块需要接收同一组参数。

具体例子：

- 按钮点击通知日志、统计和音效模块。
- 温度变化通知显示、记录和报警模块。
- 下载进度通知进度条、速度计算器和日志模块。
- 文件保存完成通知缓存清理器和界面刷新模块。

## 21. 不适合直接使用信号槽的场景

- 必须持久保存事件，等待稍后处理。
- 需要跨线程排队。
- 接收方处理时间很长，发送方不能等待。
- 需要严格的生产者和消费者顺序。
- 需要事件回放。

这些需求需要队列、线程池或消息系统参与。

## 22. 一个完整示例：下载进度

定义信号：

```cpp
Signal<int> DownloadProgress;
```

进度条注册：

```cpp
auto progress_bar_connection =
    DownloadProgress.Connect(
        [](int percent) {
          UpdateProgressBar(percent);
        });
```

速度统计注册：

```cpp
auto speed_connection =
    DownloadProgress.Connect(
        [](int percent) {
          UpdateDownloadSpeed(percent);
        });
```

日志模块注册：

```cpp
auto log_connection =
    DownloadProgress.Connect(
        [](int percent) {
          Log("download: ", percent, "%");
        });
```

下载器产生事件：

```cpp
for (int percent = 0; percent <= 100; percent += 5) {
  DownloadProgress(percent);
}
```

每个进度值都会同步通知三个已连接槽。

## 23. 信号槽运行流程总结

```text
创建 Signal
  -> 多个模块 Connect 回调
  -> Signal 保存回调和 Connection 信息
  -> 事件产生时调用 Signal
  -> 遍历当前回调
  -> 执行每个连接中的回调
  -> Disconnect 移除某个连接
  -> Signal 销毁时断开全部槽
```

## 24. 面试基础问答

### Signal 是什么？

Signal 是事件源，保存一组槽，并在事件发生时把参数广播给这些槽。

### Slot 是什么？

Slot 表示一个具体回调注册，保存回调和当前连接状态。

### Connection 是什么？

Connection 是 Connect 返回的句柄，用于标识并操作某一次槽注册。

### 为什么需要 Connection？

同一个 Signal 可以连接多个回调，Connection 用来只断开指定的一次连接。

### 一个 Signal 可以连接多个槽吗？

可以。一次触发会遍历并调用所有仍连接的槽。

### 信号槽是异步的吗？

源码中的基础信号槽是同步调用。触发线程直接执行回调，除非调用方另外把回调放到线程池或队列中。

### 信号槽是事件队列吗？

不是。信号槽不保存待处理事件，它调用已经注册的回调。

### 回调参数可以是大对象吗？

可以使用 const 引用参数避免复制，但必须保证引用对象在回调执行期间有效。

### 断开连接后回调还会执行吗？

之后触发时会跳过断开槽。如果回调在断开前已经开始执行，本次执行不会被撤销。

### 触发期间新连接的槽会立即执行吗？

当前触发通常使用开始时的槽快照，新槽在下一次触发时执行。

### 为什么接收方通常捕获 shared_ptr？

为了延长被捕获对象的生命周期，避免回调执行时捕获对象已经销毁。

## 25. 学习信号槽时只需先记住五句话

1. Signal 保存回调列表并广播参数。
2. Slot 保存一个回调和连接状态。
3. Connect 注册回调，Disconnect 取消指定注册。
4. 触发是同步调用当前已连接槽，不是事件队列。
5. 回调捕获对象和 Signal 的生命周期必须覆盖触发过程。
