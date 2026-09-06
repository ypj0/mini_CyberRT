#include "time/duration.h"

#include <chrono>
#include <thread>

namespace cyber {
namespace time {

Duration::Duration(int64_t nanoseconds) {
  value_ = std::chrono::nanoseconds(nanoseconds);
}

Duration::Duration(int nanoseconds) {
  value_ = std::chrono::nanoseconds(nanoseconds);
}

Duration::Duration(double seconds) {
  value_ = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::duration<double>(seconds));
}

Duration::Duration(uint32_t seconds, uint32_t nanoseconds) {
  value_ = std::chrono::seconds(seconds) + std::chrono::nanoseconds(nanoseconds);
}

Duration::Duration(const Duration &other) {
  value_ = other.value_;
}

Duration &Duration::operator=(const Duration &other) {
  this->value_ = other.value_;
  return *this;
}

double Duration::ToSecond() const {
  return std::chrono::duration<double>(value_).count();
}

int64_t Duration::ToNanosecond() const {
  return value_.count();
}

bool Duration::IsZero() const {
  return value_ == std::chrono::nanoseconds::zero();
}

void Duration::Sleep() const {
  std::this_thread::sleep_for(value_);
}

Duration Duration::operator+(const Duration &rhs) const {
  return Duration((value_ + rhs.value_).count());
}

Duration Duration::operator-(const Duration &rhs) const {
  return Duration((value_ - rhs.value_).count());
}

Duration Duration::operator-() const {
  return Duration((-value_).count());
}

Duration Duration::operator*(double scale) const {
  const auto scaled =
      std::chrono::duration<double>(value_) * scale;
  return Duration(std::chrono::duration_cast<std::chrono::nanoseconds>(
                      scaled)
                      .count());
}

Duration &Duration::operator+=(const Duration &rhs) {
  value_ += rhs.value_;
  return *this;
}

Duration &Duration::operator-=(const Duration &rhs) {
  value_ -= rhs.value_;
  return *this;
}

Duration &Duration::operator*=(double scale) {
  const auto scaled =
      std::chrono::duration<double>(value_) * scale;
  value_ = std::chrono::duration_cast<std::chrono::nanoseconds>(scaled);
  return *this;
}

bool Duration::operator==(const Duration &rhs) const {
  return value_ == rhs.value_;
}

bool Duration::operator!=(const Duration &rhs) const {
  return value_ != rhs.value_;
}

bool Duration::operator>(const Duration &rhs) const {
  return value_ > rhs.value_;
}

bool Duration::operator<(const Duration &rhs) const {
  return value_ < rhs.value_;
}

bool Duration::operator>=(const Duration &rhs) const {
  return value_ >= rhs.value_;
}

bool Duration::operator<=(const Duration &rhs) const {
  return value_ <= rhs.value_;
}

}  // namespace time
}  // namespace cyber
