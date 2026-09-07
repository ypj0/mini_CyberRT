# CyberRT Logger 快速学习指南

目标：用 60-90 分钟掌握当前日志模块的完整调用链、文件管理、日志格式、等级过滤和轮转机制，并能够回答常见面试题。

当前日志模块位于 `base` 同级目录：

```text
common/
  log.h
  macros.h

log/
  logger.h
  logger.cpp
  logstream.h
```

命名空间：

```cpp
cyber::logger
```

## 1. 不要按文件顺序逐行阅读

推荐顺序：

```text
common/log.h
  -> log/logstream.h
  -> log/logger.h
  -> log/logger.cpp 的 LogPath/open
  -> log/logger.cpp 的 log/rotate
  -> tests/log_test.cpp
```

原因：

1. 先看调用入口。
2. 再看流式日志如何暂存。
3. 再看 Logger 的公共状态。
4. 最后看路径、格式化和文件输出。

## 2. 先记住四个对象和文件

```text
common/log.h
    定义 AINFO、log_info 等日志宏

LogStream
    暂存 AINFO << ... 产生的内容

Logger
    管理日志等级、文件、控制台输出和轮转

LoggerPaths 测试
    验证路径限制、追加、轮转和失败处理
```

核心关系：

```text
AINFO 宏
  -> Logger::Instance()
  -> Logger::logStream()
  -> LogStream
  -> LogStream 析构
  -> Logger::log
  -> 控制台和文件
```

## 3. 两条日志调用链

### printf 方式

代码：

```cpp
log_info("value=%d", value);
```

宏展开：

```cpp
Logger::Instance()->log(
    Logger::LOG_INFO,
    __FILE__,
    __LINE__,
    "value=%d",
    value);
```

调用链：

```text
log_info
  -> Logger::log
  -> 等级过滤
  -> 生成时间、级别、文件、行号
  -> vsnprintf 格式化业务内容
  -> 控制台输出
  -> 写入文件并 flush
  -> 检查轮转
```

### 流式方式

代码：

```cpp
AINFO << "value=" << value;
```

宏展开：

```cpp
Logger::Instance()->logStream(
    Logger::LOG_INFO,
    __FILE__,
    __LINE__)
    << "value="
    << value;
```

`logStream()` 返回临时 `LogStream`。

每个 `<<` 写入 `LogStream` 内部的 `ostringstream`：

```cpp
template <typename T>
LogStream& operator<<(const T& msg) {
  m_stream << msg;
  return *this;
}
```

完整语句结束后，临时 `LogStream` 析构：

```cpp
~LogStream() {
  Logger::Instance()->log(
      m_level,
      m_file,
      m_line,
      "%s",
      m_stream.str().c_str());
}
```

因此一个流式语句只写入一次文件。

## 4. Logger 的五个主要状态

```cpp
string m_filename;
ofstream m_fout;
int m_max;
int m_len;
int m_level;
bool m_console;
```

### `m_filename`

当前日志文件的绝对路径。

### `m_fout`

日志文件输出流。

### `m_max`

轮转阈值。

```cpp
0 表示不轮转
> 0 表示达到该字节数后轮转
```

### `m_len`

当前日志文件累计字节数。

### `m_level`

最低输出等级。

默认：

```cpp
LOG_DEBUG
```

### `m_console`

是否同时输出到控制台。

默认：

```cpp
true
```

## 5. 日志等级过滤

等级顺序：

```text
LOG_DEBUG = 0
LOG_INFO  = 1
LOG_WARN  = 2
LOG_ERROR = 3
LOG_FATAL = 4
```

过滤逻辑：

```cpp
if (m_level > level) {
  return;
}
```

例如：

```cpp
Logger::Instance()->level(Logger::LOG_WARN);
```

此时：

```text
DEBUG 不输出
INFO 不输出
WARN 输出
ERROR 输出
FATAL 输出
```

## 6. Logger 单例

Logger 使用：

```cpp
DECLARE_SINGLETON(Logger)
```

获取实例：

```cpp
Logger::Instance()
```

宏内部使用：

```cpp
std::once_flag
std::call_once
```

保证初始化只执行一次。

使用示例：

```cpp
auto logger = Logger::Instance();
logger->console(false);
logger->level(Logger::LOG_INFO);
logger->max(1024 * 1024);
```

## 7. Logger_Init 如何选择日志路径

调用：

```cpp
Logger_Init("app");
```

最终写到哪里，取决于以下步骤。

### 第一步：只保留 basename

```cpp
const string::size_type slash = filename.find_last_of("/\\");
string name = filename.substr(
    slash == string::npos ? 0 : slash + 1);
```

例如：

```text
../../logs/app.log
```

只保留：

```text
app.log
```

### 第二步：补充 `.log`

```cpp
if (name.size() < 4 ||
    name.substr(name.size() - 4) != ".log") {
  name += ".log";
}
```

```text
app -> app.log
```

### 第三步：确定项目根目录

优先读取：

```cpp
CMW_PATH
```

未设置时使用编译期定义：

```cpp
CMW_PROJECT_ROOT
```

然后使用：

```cpp
realpath(root, resolved_root)
```

得到真实绝对路径。

### 第四步：日志目录

固定为：

```text
<project-root>/log
```

### 第五步：创建和检查目录

```cpp
mkdir(directory.c_str(), 0755)
```

如果目录已存在，`errno == EEXIST` 是允许的。

随后使用：

```cpp
S_ISDIR
```

确认目标是目录。

### 第六步：检查日志文件

如果目标已经存在：

```cpp
S_ISREG
```

确认它是普通文件。

如果目标是符号链接，会抛出 `std::logic_error`。

### 第七步：追加打开

```cpp
m_fout.open(path, std::ios::app);
```

追加模式表示：

```text
已有日志保留
新日志写末尾
重复 Logger_Init 不覆盖原文件
```

打开后记录当前长度：

```cpp
m_fout.seekp(0, std::ios::end);
m_len = m_fout.tellp();
```

## 8. Logger::log 的完整执行流程

方法：

```cpp
void Logger::log(
    Level level,
    const char* file,
    int line,
    const char* format,
    ...);
```

### 第一步：等级过滤

```cpp
if (m_level > level) {
  return;
}
```

### 第二步：检查文件状态

```cpp
if (m_fout.fail()) {
  return;
}
```

### 第三步：时间戳

```cpp
time_t ticks = time(NULL);
struct tm* ptm = localtime(&ticks);
```

格式：

```text
%Y-%m-%d %H:%M:%S
```

### 第四步：生成日志前缀

格式：

```cpp
"%s %s %s:%d "
```

字段：

```text
时间
等级
文件
行号
```

示例：

```text
2026-12-14 10:30:15 INFO node.cpp:42
```

### 第五步：计算缓冲区大小

第一次调用：

```cpp
snprintf(NULL, 0, fmt, ...)
```

只返回所需字符数，不写入内容。

第二次调用：

```cpp
snprintf(buffer, len + 1, fmt, ...)
```

执行实际格式化。

### 第六步：格式化业务内容

业务 `format` 使用同样方式：

```cpp
len = vsnprintf(NULL, 0, format, arg_ptr);
```

分配 `len + 1` 字节后再次执行：

```cpp
vsnprintf(content, len + 1, format, arg_ptr);
```

### 第七步：控制台输出

```cpp
if (m_console) {
  std::cout << str << std::endl;
}
```

### 第八步：写文件并刷新

```cpp
m_fout << str;
m_fout.flush();
```

### 第九步：检查轮转

```cpp
if (m_max > 0 && m_len >= m_max) {
  rotate();
}
```

## 9. 日志轮转流程

设置：

```cpp
Logger::Instance()->max(1024 * 1024);
```

达到阈值后：

```text
1. close 当前日志
2. 生成时间后缀
3. rename 当前日志
4. 重新打开原文件名
```

时间后缀格式：

```text
.%Y-%m-%d_%H-%M-%S
```

例如：

```text
app.log
```

轮转为：

```text
app.log.2026-12-14_10-30-15
```

然后重新创建：

```text
app.log
```

## 10. 控制台输出

默认：

```cpp
m_console = true
```

开启：

```cpp
Logger::Instance()->console(true);
```

关闭：

```cpp
Logger::Instance()->console(false);
```

关闭后只写文件。

## 11. 最小运行示例

```cpp
#include "common/log.h"

int main() {
  Logger_Init("application");

  Logger::Instance()->console(true);
  Logger::Instance()->level(Logger::LOG_DEBUG);
  Logger::Instance()->max(1024 * 1024);

  ADEBUG << "application debug";
  AINFO << "application started";
  log_info("worker count=%d", 4);
  AWARN << "cache is nearly full";
  AERROR << "request failed";

  Logger::Instance()->close();
}
```

日志文件：

```text
mini_CyberRT/log/application.log
```

## 12. 60 分钟学习计划

### 0-10 分钟：调用入口

阅读 `common/log.h`。

记住：

- `Logger_Init` 打开文件。
- `AINFO` 等返回临时 `LogStream`。
- `log_info` 等直接调用 `Logger::log`。

### 10-20 分钟：LogStream

阅读 `log/logstream.h`。

回答：

- 为什么一个流式语句只写一次文件？
- 日志内容暂存在哪里？
- 哪个函数最终调用 Logger？

### 20-30 分钟：Logger 状态

阅读 `log/logger.h`。

记住：

- 日志等级。
- 文件流。
- 当前长度。
- 轮转阈值。
- 控制台开关。

### 30-50 分钟：open 和 log

阅读 `log/logger.cpp`。

重点追踪：

```text
Logger_Init
  -> LogPath
  -> open
  -> log
  -> flush
  -> rotate
```

### 50-60 分钟：测试

阅读 `tests/log_test.cpp`。

重点：

- 默认项目根目录。
- `CMW_PATH` 覆盖。
- 路径只保留 basename。
- 重复打开采用追加。
- 达到大小后轮转。
- 目录和文件类型检查。
- 符号链接被拒绝。

## 13. 闭卷自测题

1. `AINFO << "x"` 在什么时候真正写文件？
2. `LogStream` 为什么保存 `ostringstream`？
3. `Logger::logStream()` 返回临时对象后，谁触发实际写入？
4. `m_level` 如何过滤日志？
5. `m_max` 和 `m_len` 分别负责什么？
6. `m_fout.flush()` 的作用是什么？
7. Logger 为什么只使用传入路径的 basename？
8. `CMW_PATH` 和 `CMW_PROJECT_ROOT` 的优先级是什么？
9. 日志达到大小阈值后执行哪些步骤？
10. 为什么日志目录和文件要通过 `lstat` 检查类型？

## 14. 自测标准答案要点

1. 临时 `LogStream` 在完整表达式结束时析构，析构函数调用 `Logger::log`。
2. 暂存多个 `<<` 的内容，最后一次性提交。
3. `LogStream` 析构函数。
4. `if (m_level > level)` 时丢弃低于阈值的日志。
5. `m_max` 是轮转阈值；`m_len` 是当前文件累计字节数。
6. 把流缓冲区内容立即提交到文件。
7. 防止调用者通过相对路径把日志写到项目日志目录之外。
8. 先读 `CMW_PATH`，没有再使用 `CMW_PROJECT_ROOT`。
9. 关闭文件、生成时间后缀、rename 当前文件、重新打开原文件名。
10. 确保日志目录确实是目录、日志目标确实是普通文件，并拒绝符号链接。

## 15. 面试标准回答

### 日志模块整体结构是什么？

> `common/log.h` 提供日志宏；流式宏创建一个临时 `LogStream`，后者用 `ostringstream` 暂存内容，并在析构时调用 Logger；`Logger` 是单例，负责等级过滤、日志格式化、文件输出、控制台输出和轮转；具体文件路径由 `LogPath` 在项目根目录的 `log` 子目录中生成。

### 流式日志如何确保只写一次？

> 每次 `<<` 只把内容写入 `LogStream::m_stream`。整条语句结束后临时 `LogStream` 析构，析构函数调用一次 `Logger::log`，所以不会在每次 `<<` 时写文件。

### 为什么使用两阶段格式化？

> 第一次 `snprintf` 或 `vsnprintf` 传入空指针和长度 0，只计算所需字符数；第二次按精确大小分配缓冲区并正式格式化，避免固定缓冲区截断。

### 日志轮转如何实现？

> `m_len` 累计当前文件大小，超过 `m_max` 后 `rotate` 关闭文件，把原文件重命名为带时间戳的文件，再重新打开原文件名。

### 日志路径有哪些约束？

> 只保留文件 basename，统一补 `.log`；项目根目录来自 `CMW_PATH` 或 `CMW_PROJECT_ROOT`；固定写入项目根目录下的 `log`；目录必须是目录，文件必须是普通文件，符号链接会被拒绝。

## 16. 掌握判定

如果能够不看资料完成以下任务，日志模块即可进入面试可回答状态：

- 手写 `AINFO` 的宏展开。
- 说明 `LogStream` 的 RAII 析构写入。
- 说明 printf 与流式两种调用链。
- 解释等级过滤、长度统计和轮转。
- 解释日志文件路径如何确定。
- 说明 `flush` 的时机。
- 根据测试描述重复打开、轮转和非法路径行为。
