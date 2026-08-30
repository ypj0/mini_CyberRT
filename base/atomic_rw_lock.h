#pragma once

#include <atomic>
#include <cstdint>
#include <thread>

#include "base/rw_lock_guard.h"

namespace cyber {
namespace base {

class AtomicRWLock {
  friend class ReadLockGuard<AtomicRWLock>;
  friend class WriteLockGuard<AtomicRWLock>;

 public:
  static const int32_t RW_LOCK_FREE = 0; // 标志位，代表此时没有线程持有锁，可读可写
  static const int32_t WRITE_EXCLUSIVE = -1; // 标志位，代表此时有线程持有写锁，其他线程不可读不可写
  static const uint32_t MAX_RETRY_TIMES = 5; // 最大重试次数，超过该次数后会让出CPU，避免CPU空转
  AtomicRWLock() {}
  explicit AtomicRWLock(bool write_first) : write_first_(write_first) {}

 private:
  // all these function only can used by ReadLockGuard/WriteLockGuard;
  void ReadLock();
  void WriteLock();

  void ReadUnlock();
  void WriteUnlock();

  AtomicRWLock(const AtomicRWLock&) = delete;
  AtomicRWLock& operator=(const AtomicRWLock&) = delete;
  std::atomic<uint32_t> write_lock_wait_num_ = {0}; // 代表有多少个线程正在等待写锁
  std::atomic<int32_t> lock_num_ = {0}; // 代表持有锁的线程数量, 0: 没有线程持有锁， >0: 有N个读者， -1: 有且只有一个写者
  bool write_first_ = true; // 默认写优先，避免写线程饥饿
};

inline void AtomicRWLock::ReadLock() {
    // lock_num_ 从N 到N + 1
    uint32_t retry_times = 0;
    int32_t lock_num = lock_num_.load();
    if(write_first_) {
        do {
            while(lock_num < RW_LOCK_FREE || write_lock_wait_num_.load() > 0) {
                if(++retry_times == MAX_RETRY_TIMES) {
                    std::this_thread::yield();
                    retry_times = 0;
                }
                lock_num = lock_num_.load();
            }
        } while(!lock_num_.compare_exchange_weak(lock_num, lock_num + 1, std::memory_order_acq_rel, std::memory_order_relaxed));
    } else {
        do {
            while(lock_num < RW_LOCK_FREE) {
                if(++retry_times == MAX_RETRY_TIMES) {
                    std::this_thread::yield();
                    retry_times = 0;
                }
                lock_num = lock_num_.load();
            }
        }while (!lock_num_.compare_exchange_weak(lock_num, lock_num + 1, std::memory_order_acq_rel, std::memory_order_relaxed));
    }
}

inline void AtomicRWLock::WriteLock() {
    int32_t rw_lock_free = RW_LOCK_FREE;
    uint32_t retry_times = 0;
    write_lock_wait_num_.fetch_add(1);
    while(!lock_num_.compare_exchange_weak(rw_lock_free, WRITE_EXCLUSIVE, std::memory_order_acq_rel, std::memory_order_relaxed)) {
        rw_lock_free = RW_LOCK_FREE;
        if(++retry_times == MAX_RETRY_TIMES) {
            std::this_thread::yield();
            retry_times = 0;
        }
    }
    write_lock_wait_num_.fetch_sub(1);
}

inline void AtomicRWLock::ReadUnlock() { lock_num_.fetch_sub(1); }

inline void AtomicRWLock::WriteUnlock() { lock_num_.fetch_add(1); }

}   // namespace base
}   // namespace cyber
