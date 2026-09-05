#include "time/rate.h"

#include <iostream>

namespace cyber {
namespace time {

Rate::Rate(double frequency)
    : start_(Time::Now()),
      expected_cycle_time_(1.0 / frequency),
      actual_cycle_time_(0.0) {}

Rate::Rate(uint64_t nanoseconds)
    : start_(Time::Now()),
      expected_cycle_time_(static_cast<int64_t>(nanoseconds)),
      actual_cycle_time_(0.0) {}

Rate::Rate(const Duration &duration)
    : start_(Time::Now()),
      expected_cycle_time_(duration),
      actual_cycle_time_(0.0) {}

Duration Rate::CycleTime() const {
  return actual_cycle_time_;
}

void Rate::Reset() {
  start_ = Time::Now();
}

void Rate::Sleep() {
  Time expected_end = start_ + expected_cycle_time_;
  Time actual_end = Time::Now();

  if (actual_end < start_) {
    std::cout << "Detect backward jumps in time" << std::endl;
    expected_end = actual_end + expected_cycle_time_;
  }

  Duration sleep_time = expected_end - actual_end;
  actual_cycle_time_ = actual_end - start_;
  start_ = expected_end;

  if (sleep_time < Duration(0.0)) {
    std::cout << "Detect forward jumps in time" << std::endl;
    if (actual_end > expected_end + expected_cycle_time_) {
      start_ = actual_end;
    }
    return;
  }

  Time::SleepUntil(expected_end);
}

}  // namespace time
}  // namespace cyber
