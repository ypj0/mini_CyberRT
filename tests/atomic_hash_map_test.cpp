#include "base/atomic_hash_map.h"

#include <gtest/gtest.h>

#include <atomic>
#include <barrier>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace cyber {
namespace base {
namespace {

static_assert(ValidAtomicHashMapKey<int, 128>);
static_assert(!ValidAtomicHashMapKey<double, 128>);
static_assert(!ValidAtomicHashMapKey<int, 127>);

TEST(AtomicHashMapTest, MissingKeyIsReportedWithoutChangingOutputs) {
  AtomicHashMap<int, std::string, 16> map;

  EXPECT_FALSE(map.Has(42));

  std::string value = "unchanged";
  EXPECT_FALSE(map.Get(42, &value));
  EXPECT_EQ(value, "unchanged");

  std::string* value_ptr = nullptr;
  EXPECT_FALSE(map.Get(42, &value_ptr));
  EXPECT_EQ(value_ptr, nullptr);
}

TEST(AtomicHashMapTest, SetSupportsDefaultCopyMoveAndUpdate) {
  AtomicHashMap<int, std::string, 16> map;

  map.Set(1);
  std::string value = "non-empty";
  ASSERT_TRUE(map.Get(1, &value));
  EXPECT_TRUE(value.empty());

  map.Set(2, std::string("copy"));
  ASSERT_TRUE(map.Get(2, &value));
  EXPECT_EQ(value, "copy");

  map.Set(3, std::string("move"));
  ASSERT_TRUE(map.Get(3, &value));
  EXPECT_EQ(value, "move");

  map.Set(2, std::string("updated-copy"));
  ASSERT_TRUE(map.Get(2, &value));
  EXPECT_EQ(value, "updated-copy");

  map.Set(3, std::string("updated-move"));
  ASSERT_TRUE(map.Get(3, &value));
  EXPECT_EQ(value, "updated-move");

  std::string* value_ptr = nullptr;
  ASSERT_TRUE(map.Get(1, &value_ptr));
  ASSERT_NE(value_ptr, nullptr);
  EXPECT_TRUE(value_ptr->empty());
}

TEST(AtomicHashMapTest, HandlesKeysThatCollideInTheSameBucket) {
  // With TableSize == 8, all keys below have low bits equal to 3.
  AtomicHashMap<int, int, 8> map;
  const std::vector<int> keys = {27, 11, -5, 19, 3};

  for (int key : keys) {
    map.Set(key, key * 10);
  }

  for (int key : keys) {
    EXPECT_TRUE(map.Has(key)) << "key=" << key;
    int value = 0;
    ASSERT_TRUE(map.Get(key, &value)) << "key=" << key;
    EXPECT_EQ(value, key * 10) << "key=" << key;
  }

  map.Set(19, 1900);
  int updated_value = 0;
  ASSERT_TRUE(map.Get(19, &updated_value));
  EXPECT_EQ(updated_value, 1900);

  EXPECT_FALSE(map.Has(4));
  EXPECT_FALSE(map.Has(12));
}

TEST(AtomicHashMapTest, ConcurrentWritersInsertDistinctKeys) {
  constexpr int kThreadCount = 8;
  constexpr int kKeysPerThread = 256;
  AtomicHashMap<int, int, 64> map;
  std::barrier start(kThreadCount + 1);
  std::vector<std::thread> workers;
  std::atomic<int> failures{0};

  for (int thread_id = 0; thread_id < kThreadCount; ++thread_id) {
    workers.emplace_back([&, thread_id] {
      start.arrive_and_wait();
      for (int i = 0; i < kKeysPerThread; ++i) {
        const int key = thread_id * kKeysPerThread + i;
        map.Set(key, key * 2 + 1);
      }
    });
  }

  start.arrive_and_wait();
  for (auto& worker : workers) {
    worker.join();
  }

  for (int key = 0; key < kThreadCount * kKeysPerThread; ++key) {
    int value = 0;
    if (!map.Get(key, &value) || value != key * 2 + 1) {
      ++failures;
    }
  }

  EXPECT_EQ(failures.load(), 0);
}

TEST(AtomicHashMapTest, ConcurrentWritersUpdateTheSameKey) {
  constexpr int kThreadCount = 8;
  constexpr int kUpdatesPerThread = 1000;
  AtomicHashMap<int, int, 16> map;
  std::barrier start(kThreadCount + 1);
  std::vector<std::thread> workers;

  for (int thread_id = 0; thread_id < kThreadCount; ++thread_id) {
    workers.emplace_back([&, thread_id] {
      start.arrive_and_wait();
      for (int i = 0; i < kUpdatesPerThread; ++i) {
        map.Set(42, (thread_id << 16) | i);
      }
    });
  }

  start.arrive_and_wait();
  for (auto& worker : workers) {
    worker.join();
  }

  ASSERT_TRUE(map.Has(42));
  int value = -1;
  ASSERT_TRUE(map.Get(42, &value));
  EXPECT_LT(value >> 16, kThreadCount);
  EXPECT_GE(value >> 16, 0);
  EXPECT_LT(value & 0xffff, kUpdatesPerThread);
}

TEST(AtomicHashMapTest, ConcurrentHasIsSafeDuringInsertion) {
  constexpr int kWriterCount = 4;
  constexpr int kReaderCount = 4;
  constexpr int kKeyCount = 1024;
  constexpr int kReaderIterations = 20000;
  AtomicHashMap<int, int, 64> map;
  std::barrier start(kWriterCount + kReaderCount + 1);
  std::vector<std::thread> workers;

  for (int writer_id = 0; writer_id < kWriterCount; ++writer_id) {
    workers.emplace_back([&, writer_id] {
      start.arrive_and_wait();
      for (int key = writer_id; key < kKeyCount; key += kWriterCount) {
        map.Set(key, key);
      }
    });
  }

  for (int reader_id = 0; reader_id < kReaderCount; ++reader_id) {
    workers.emplace_back([&, reader_id] {
      start.arrive_and_wait();
      for (int i = 0; i < kReaderIterations; ++i) {
        const int key = (reader_id + i) % kKeyCount;
        (void)map.Has(key);
      }
    });
  }

  start.arrive_and_wait();
  for (auto& worker : workers) {
    worker.join();
  }

  for (int key = 0; key < kKeyCount; ++key) {
    EXPECT_TRUE(map.Has(key)) << "key=" << key;
  }
}

TEST(AtomicHashMapTest, ConcurrentGetsAreSafeAfterWritersFinish) {
  constexpr int kReaderCount = 6;
  constexpr int kKeyCount = 512;
  AtomicHashMap<int, std::string, 64> map;

  for (int key = 0; key < kKeyCount; ++key) {
    map.Set(key, std::to_string(key));
  }

  std::barrier start(kReaderCount + 1);
  std::vector<std::thread> readers;
  std::atomic<int> failures{0};

  for (int reader_id = 0; reader_id < kReaderCount; ++reader_id) {
    readers.emplace_back([&, reader_id] {
      start.arrive_and_wait();
      for (int key = reader_id; key < kKeyCount; key += kReaderCount) {
        std::string value;
        if (!map.Get(key, &value) || value != std::to_string(key)) {
          ++failures;
          continue;
        }

        std::string* value_ptr = nullptr;
        if (!map.Get(key, &value_ptr) || value_ptr == nullptr ||
            *value_ptr != std::to_string(key)) {
          ++failures;
        }
      }
    });
  }

  start.arrive_and_wait();
  for (auto& reader : readers) {
    reader.join();
  }

  EXPECT_EQ(failures.load(), 0);
}

TEST(AtomicHashMapTest, SynchronizedGetAndSetOnSameKey) {
  constexpr int kThreadCount = 6;
  constexpr int kOperationsPerThread = 2000;
  AtomicHashMap<int, int, 16> map;
  std::mutex map_mutex;
  std::barrier start(kThreadCount + 1);
  std::vector<std::thread> workers;
  std::atomic<int> failures{0};

  map.Set(7, 0);

  for (int thread_id = 0; thread_id < kThreadCount; ++thread_id) {
    workers.emplace_back([&, thread_id] {
      start.arrive_and_wait();
      for (int i = 0; i < kOperationsPerThread; ++i) {
        std::lock_guard<std::mutex> lock(map_mutex);
        if ((thread_id + i) % 2 == 0) {
          map.Set(7, (thread_id << 16) | i);
        } else {
          int value = -1;
          if (!map.Get(7, &value)) {
            ++failures;
          }
        }
      }
    });
  }

  start.arrive_and_wait();
  for (auto& worker : workers) {
    worker.join();
  }

  EXPECT_EQ(failures.load(), 0);
  EXPECT_TRUE(map.Has(7));
}

struct SlowCopyValue {
  int value = 0;

  SlowCopyValue() = default;
  explicit SlowCopyValue(int input) : value(input) {}
  SlowCopyValue(const SlowCopyValue&) = default;

  SlowCopyValue& operator=(const SlowCopyValue& other) {
    std::this_thread::sleep_for(std::chrono::microseconds(50));
    value = other.value;
    return *this;
  }
};

// This test documents the known lifetime race from the upstream implementation.
// Run it explicitly with AddressSanitizer after removing DISABLED_:
// --gtest_also_run_disabled_tests
// --gtest_filter=AtomicHashMapTest.ConcurrentGetAndSetSameKeyKnownHazard
TEST(AtomicHashMapTest, DISABLED_ConcurrentGetAndSetSameKeyKnownHazard) {
  constexpr int kReaderCount = 4;
  constexpr int kWriteCount = 2000;
  AtomicHashMap<int, SlowCopyValue, 16> map;
  std::barrier start(kReaderCount + 1);
  std::atomic<bool> stop{false};
  std::vector<std::thread> readers;

  map.Set(7, SlowCopyValue(0));

  for (int i = 0; i < kReaderCount; ++i) {
    readers.emplace_back([&] {
      start.arrive_and_wait();
      SlowCopyValue value;
      while (!stop.load(std::memory_order_relaxed)) {
        map.Get(7, &value);
      }
    });
  }

  start.arrive_and_wait();
  for (int i = 0; i < kWriteCount; ++i) {
    map.Set(7, SlowCopyValue(i));
  }
  stop.store(true, std::memory_order_relaxed);

  for (auto& reader : readers) {
    reader.join();
  }
}

}  // namespace
}  // namespace base
}  // namespace cyber
