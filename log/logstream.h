#ifndef CMW_LOG_LOGSTREAM_H_
#define CMW_LOG_LOGSTREAM_H_

#include <iostream>
#include <sstream>

#include "log/logger.h"

namespace cyber {
namespace logger {

class LogStream {
 public:
  LogStream(Logger::Level level, const char *file, int line)
      : m_level(level), m_file(file), m_line(line) {}

  ~LogStream() {
    // 临时 LogStream 析构时，将缓冲区内容交给 Logger。
    Logger::Instance()->log(m_level, m_file, m_line, "%s",
                            m_stream.str().c_str());
  }

  template <typename T>
  LogStream &operator<<(const T &msg) {
    m_stream << msg;
    return *this;
  }

  LogStream(const LogStream &other)
      : m_level(other.m_level),
        m_file(other.m_file),
        m_line(other.m_line),
        m_stream(other.m_stream.str()) {
    std::cout << "debug logstream!" << std::endl;
  }

 private:
  Logger::Level m_level;
  const char *m_file;
  int m_line;
  std::ostringstream m_stream;
};

}  // namespace logger
}  // namespace cyber

#endif  // CMW_LOG_LOGSTREAM_H_
