#include "base/atomic_rw_lock.h"

#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <thread>
#include <type_traits>
#include <vector>

namespace cyber {
namespace base {
namespace {

template <typename Predicate>
bool WaitUntil(Predicate predicate,
               std::chrono::milliseconds timeout =
                   std::chrono::milliseconds(2000)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return predicate();
}

struct RecordingRWLock {
  int read_lock_count = 0;
  int read_unlock_count = 0;
  int write_lock_count = 0;
  int write_unlock_count = 0;

  void ReadLock() { ++read_lock_count; }
  void ReadUnlock() { ++read_unlock_count; }
  void WriteLock() { ++write_lock_count; }
  void WriteUnlock() { ++write_unlock_count; }
};

static_assert(
    !std::is_copy_constructible_v<ReadLockGuard<RecordingRWLock>>);
static_assert(
    !std::is_copy_assignable_v<ReadLockGuard<RecordingRWLock>>);
static_assert(
    !std::is_copy_constructible_v<WriteLockGuard<RecordingRWLock>>);
static_assert(
    !std::is_copy_assignable_v<WriteLockGuard<RecordingRWLock>>);

TEST(RWLockGuardTest, DelegatesLockOperationsAndSupportsExceptions) {
  RecordingRWLock lock;

  {
    ReadLockGuard<RecordingRWLock> guard(lock);
    EXPECT_EQ(lock.read_lock_count, 1);
    EXPECT_EQ(lock.read_unlock_count, 0);
  }
  EXPECT_EQ(lock.read_unlock_count, 1);

  try {
    ReadLockGuard<RecordingRWLock> guard(lock);
    throw 42;
  } catch (int) {
  }
  EXPECT_EQ(lock.read_lock_count, 2);
  EXPECT_EQ(lock.read_unlock_count, 2);

  {
    WriteLockGuard<RecordingRWLock> guard(lock);
    EXPECT_EQ(lock.write_lock_count, 1);
    EXPECT_EQ(lock.write_unlock_count, 0);
  }
  EXPECT_EQ(lock.write_unlock_count, 1);

  try {
    WriteLockGuard<RecordingRWLock> guard(lock);
    throw 42;
  } catch (int) {
  }
  EXPECT_EQ(lock.write_lock_count, 2);
  EXPECT_EQ(lock.write_unlock_count, 2);
}

TEST(AtomicRWLockTest, MultipleReadersMayEnterConcurrently) {
  constexpr int kReaderCount = 6;
  AtomicRWLock lock;
  std::barrier start(kReaderCount + 1);
  std::atomic<int> entered{0};
  std::atomic<bool> release{false};
  std::vector<std::thread> readers;

  for (int i = 0; i < kReaderCount; ++i) {
    readers.emplace_back([&] {
      start.arrive_and_wait();
      ReadLockGuard<AtomicRWLock> guard(lock);
      entered.fetch_add(1, std::memory_order_release);
      while (!release.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
    });
  }

  start.arrive_and_wait();
  const bool all_entered = WaitUntil(
      [&] { return entered.load(std::memory_order_acquire) == kReaderCount; });

  release.store(true, std::memory_order_release);
  for (auto& reader : readers) {
    reader.join();
  }

  EXPECT_TRUE(all_entered);
}

TEST(AtomicRWLockTest, WriteGuardsSerializeWriters) {
  constexpr int kWriterCount = 8;
  constexpr int kIterations = 1000;
  AtomicRWLock lock;
  std::barrier start(kWriterCount + 1);
  std::atomic<int> active_writers{0};
  std::atomic<int> max_active_writers{0};
  int protected_counter = 0;
  std::vector<std::thread> writers;

  for (int i = 0; i < kWriterCount; ++i) {
    writers.emplace_back([&] {
      start.arrive_and_wait();
      for (int iteration = 0; iteration < kIterations; ++iteration) {
        WriteLockGuard<AtomicRWLock> guard(lock);

        const int active = active_writers.fetch_add(1) + 1;
        int observed = max_active_writers.load();
        while (observed < active &&
               !max_active_writers.compare_exchange_weak(observed, active)) {
        }

        ++protected_counter;
        active_writers.fetch_sub(1);
      }
    });
  }

  start.arrive_and_wait();
  for (auto& writer : writers) {
    writer.join();
  }

  EXPECT_EQ(protected_counter, kWriterCount * kIterations);
  EXPECT_EQ(max_active_writers.load(), 1);
}

TEST(AtomicRWLockTest, WriterExcludesReadersUntilUnlock) {
  constexpr int kReaderCount = 4;
  AtomicRWLock lock;
  std::atomic<bool> writer_acquired{false};
  std::atomic<bool> release_writer{false};

  std::thread writer([&] {
    WriteLockGuard<AtomicRWLock> guard(lock);
    writer_acquired.store(true, std::memory_order_release);
    while (!release_writer.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
  });

  const bool acquired = WaitUntil(
      [&] { return writer_acquired.load(std::memory_order_acquire); });
  if (!acquired) {
    release_writer.store(true, std::memory_order_release);
    writer.join();
    FAIL() << "writer did not acquire the lock";
    return;
  }

  std::atomic<int> ready_readers{0};
  std::atomic<int> entered_readers{0};
  std::vector<std::thread> readers;

  for (int i = 0; i < kReaderCount; ++i) {
    readers.emplace_back([&] {
      ready_readers.fetch_add(1, std::memory_order_release);
      ReadLockGuard<AtomicRWLock> guard(lock);
      entered_readers.fetch_add(1, std::memory_order_release);
    });
  }

  const bool readers_attempted = WaitUntil([&] {
    return ready_readers.load(std::memory_order_acquire) == kReaderCount;
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const bool blocked_while_writer_held =
      entered_readers.load(std::memory_order_acquire) == 0;

  release_writer.store(true, std::memory_order_release);
  writer.join();
  for (auto& reader : readers) {
    reader.join();
  }

  EXPECT_TRUE(readers_attempted);
  EXPECT_TRUE(blocked_while_writer_held);
  EXPECT_EQ(entered_readers.load(std::memory_order_acquire), kReaderCount);
}

TEST(AtomicRWLockTest, GuardsRestoreFreeStateAndCanBeReused) {
  AtomicRWLock lock;
  int value = 0;

  for (int i = 1; i <= 100; ++i) {
    {
      WriteLockGuard<AtomicRWLock> guard(lock);
      value = i;
    }
    {
      ReadLockGuard<AtomicRWLock> guard(lock);
      EXPECT_EQ(value, i);
    }
  }
}

}  // namespace
}  // namespace base
}  // namespace cyber
