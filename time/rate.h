#ifndef CYBER_TIME_RATE_H_
#define CYBER_TIME_RATE_H_

#include <chrono>
#include <cstdint>

#include "time/duration.h"
#include "time/time.h"

namespace cyber {
namespace time {

class Rate {
 public:
  explicit Rate(double frequency);
  explicit Rate(uint64_t nanoseconds);
  explicit Rate(const Duration &duration);
  void Sleep();
  void Reset();
  Duration CycleTime() const;
  Duration ExpectedCycleTime() const {
    return Duration(expected_cycle_time_.count());
  }

 private:
  std::chrono::steady_clock::time_point start_;
  std::chrono::nanoseconds expected_cycle_time_{0};
  std::chrono::nanoseconds actual_cycle_time_{0};
};

}  // namespace time
}  // namespace cyber

#endif  // CYBER_TIME_RATE_H_
