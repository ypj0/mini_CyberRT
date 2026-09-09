#pragma once

#ifndef CYBER_STATE_H_
#define CYBER_STATE_H_

#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <thread>

#include "common/log.h"

namespace cyber {

enum State : std::uint8_t {
  STATE_UNINITIALIZED = 0,
  STATE_INITIALIZED,
  STATE_SHUTTING_DOWN,
  STATE_SHUTDOWN,
};

inline std::atomic<State>& GetStateStorage() {
  static std::atomic<State> state{STATE_UNINITIALIZED};
  return state;
}

inline State GetState() {
  return GetStateStorage().load(std::memory_order_acquire);
}

inline void SetState(const State state) {
  GetStateStorage().store(state, std::memory_order_release);
}

inline bool OK() { return GetState() == STATE_INITIALIZED; }

inline bool IsShutdown() {
  const State state = GetState();
  return state == STATE_SHUTTING_DOWN || state == STATE_SHUTDOWN;
}

inline void WaitForShutdown() {
  while (!IsShutdown()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }
}

inline void AsyncShutdown() {
  if (kill(getpid(), SIGINT) != 0) {
    AERROR << std::strerror(errno);
  }
}

}  // namespace cyber

#endif  // CYBER_STATE_H_
