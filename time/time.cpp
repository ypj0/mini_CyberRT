#include "time/time.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <limits>
#include <sstream>
#include <thread>

namespace cyber {
namespace time {

using std::chrono::steady_clock;
using std::chrono::system_clock;

const Time Time::MAX = Time(std::numeric_limits<uint64_t>::max());
const Time Time::MIN = Time(0);

Time::Time(uint64_t nanoseconds) {
  value_ = Nanoseconds(nanoseconds);
}

Time::Time(int nanoseconds) {
  value_ = Nanoseconds(static_cast<uint64_t>(nanoseconds));
}

Time::Time(double seconds) {
  value_ = std::chrono::duration_cast<Nanoseconds>(
      std::chrono::duration<double>(seconds));
}

Time::Time(uint32_t seconds, uint32_t nanoseconds) {
  value_ = std::chrono::duration_cast<Nanoseconds>(
      std::chrono::seconds(seconds) + std::chrono::nanoseconds(nanoseconds));
}

Time::Time(const Time &other) {
  value_ = other.value_;
}

Time &Time::operator=(const Time &other) {
  this->value_ = other.value_;
  return *this;
}

Time Time::Now() {
  return Time(std::chrono::duration_cast<Nanoseconds>(
                  system_clock::now().time_since_epoch())
                  .count());
}

Time Time::MonoTime() {
  return Time(std::chrono::duration_cast<Nanoseconds>(
                  steady_clock::now().time_since_epoch())
                  .count());
}

double Time::ToSecond() const {
  return std::chrono::duration<double>(value_).count();
}

bool Time::IsZero() const {
  return value_ == Nanoseconds::zero();
}

uint64_t Time::ToNanosecond() const {
  return value_.count();
}

uint64_t Time::ToMicrosecond() const {
  return std::chrono::duration_cast<
             std::chrono::duration<uint64_t, std::micro>>(value_)
      .count();
}

std::string Time::ToString() const {
  auto nano =
      std::chrono::duration_cast<std::chrono::nanoseconds>(value_);
  system_clock::time_point tp(nano);
  auto time = system_clock::to_time_t(tp);

  struct tm stm;
  auto ret = localtime_r(&time, &stm);
  if (ret == nullptr) {
    return std::to_string(std::chrono::duration<double>(value_).count());
  }

  std::stringstream ss;
  ss << std::put_time(ret, "%F %T");
  ss << "." << std::setw(9) << std::setfill('0')
     << value_.count() % 1000000000UL;
  return ss.str();
}

void Time::SleepUntil(const Time &time) {
  system_clock::time_point tp(
      std::chrono::duration_cast<std::chrono::nanoseconds>(time.value_));
  std::this_thread::sleep_until(tp);
}

Duration Time::operator-(const Time &rhs) const {
  return Duration(
      static_cast<int64_t>((value_ - rhs.value_).count()));
}

Time Time::operator+(const Duration &rhs) const {
  return Time(
      value_.count() + static_cast<uint64_t>(rhs.ToNanosecond()));
}

Time Time::operator-(const Duration &rhs) const {
  return Time(
      value_.count() - static_cast<uint64_t>(rhs.ToNanosecond()));
}

Time &Time::operator+=(const Duration &rhs) {
  *this = *this + rhs;
  return *this;
}

Time &Time::operator-=(const Duration &rhs) {
  *this = *this - rhs;
  return *this;
}

bool Time::operator==(const Time &rhs) const {
  return value_ == rhs.value_;
}

bool Time::operator!=(const Time &rhs) const {
  return value_ != rhs.value_;
}

bool Time::operator>(const Time &rhs) const {
  return value_ > rhs.value_;
}

bool Time::operator<(const Time &rhs) const {
  return value_ < rhs.value_;
}

bool Time::operator>=(const Time &rhs) const {
  return value_ >= rhs.value_;
}

bool Time::operator<=(const Time &rhs) const {
  return value_ <= rhs.value_;
}

std::ostream &operator<<(std::ostream &os, const Time &rhs) {
  os << rhs.ToString();
  return os;
}

}  // namespace time
}  // namespace cyber
