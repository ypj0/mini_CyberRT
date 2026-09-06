#include "time/rate.h"

#include <iostream>
#include <thread>

namespace cyber {
namespace time {

Rate::Rate(double frequency)
    : start_(std::chrono::steady_clock::now()),
      expected_cycle_time_(
          std::chrono::duration_cast<std::chrono::nanoseconds>(
              std::chrono::duration<double>(1.0 / frequency))),
      actual_cycle_time_(std::chrono::nanoseconds::zero()) {}

Rate::Rate(uint64_t nanoseconds)
    : start_(std::chrono::steady_clock::now()),
      expected_cycle_time_(std::chrono::nanoseconds(nanoseconds)),
      actual_cycle_time_(std::chrono::nanoseconds::zero()) {}

Rate::Rate(const Duration &duration)
    : start_(std::chrono::steady_clock::now()),
      expected_cycle_time_(
          std::chrono::nanoseconds(duration.ToNanosecond())),
      actual_cycle_time_(std::chrono::nanoseconds::zero()) {}

Duration Rate::CycleTime() const {
  return Duration(actual_cycle_time_.count());
}

void Rate::Reset() {
  start_ = std::chrono::steady_clock::now();
}

void Rate::Sleep() {
  auto expected_end = start_ + expected_cycle_time_;
  auto actual_end = std::chrono::steady_clock::now();

  if (actual_end < start_) {
    std::cout << "Detect backward jumps in time" << std::endl;
    expected_end = actual_end + expected_cycle_time_;
  }

  auto sleep_time = expected_end - actual_end;
  actual_cycle_time_ =
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          actual_end - start_);
  start_ = expected_end;

  if (sleep_time < std::chrono::nanoseconds::zero()) {
    std::cout << "Detect forward jumps in time" << std::endl;
    if (actual_end > expected_end + expected_cycle_time_) {
      start_ = actual_end;
    }
    return;
  }

  std::this_thread::sleep_until(expected_end);
}

}  // namespace time
}  // namespace cyber
