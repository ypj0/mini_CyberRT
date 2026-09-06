#ifndef CYBER_TIME_TIME_H_
#define CYBER_TIME_TIME_H_

#include <chrono>
#include <cstdint>
#include <ostream>
#include <string>

#include "time/duration.h"

namespace cyber {
namespace time {

// explicit 用于防止整数和浮点数被意外隐式转换为时间点。
class Time {
 public:
  static const Time MAX;
  static const Time MIN;
  Time() = default;
  explicit Time(uint64_t nanoseconds);
  explicit Time(int nanoseconds);
  explicit Time(double seconds);
  Time(uint32_t seconds, uint32_t nanoseconds);
  Time(const Time &other);
  Time &operator=(const Time &other);

  static Time Now();
  static Time MonoTime();
  static void SleepUntil(const Time &time);
  double ToSecond() const;
  uint64_t ToMicrosecond() const;
  uint64_t ToNanosecond() const;
  std::string ToString() const;
  bool IsZero() const;

  Duration operator-(const Time &rhs) const;
  Time operator+(const Duration &rhs) const;
  Time operator-(const Duration &rhs) const;
  Time &operator+=(const Duration &rhs);
  Time &operator-=(const Duration &rhs);
  bool operator==(const Time &rhs) const;
  bool operator!=(const Time &rhs) const;
  bool operator>(const Time &rhs) const;
  bool operator<(const Time &rhs) const;
  bool operator>=(const Time &rhs) const;
  bool operator<=(const Time &rhs) const;

 private:
  using Nanoseconds =
      std::chrono::duration<uint64_t, std::nano>;

  Nanoseconds value_{0};
};

std::ostream &operator<<(std::ostream &os, const Time &rhs);

}  // namespace time
}  // namespace cyber

#endif  // CYBER_TIME_TIME_H_
