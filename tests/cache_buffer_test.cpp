#include "data/cache_buffer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>

#include "gtest/gtest.h"

namespace cyber {
namespace data {
namespace {

TEST(CacheBufferTest, EmptyAndInitialIndexes) {
  CacheBuffer<int> buffer(3);

  EXPECT_TRUE(buffer.Empty());
  EXPECT_FALSE(buffer.Full());
  EXPECT_EQ(buffer.Size(), 0U);
  EXPECT_EQ(buffer.Head(), 1U);
  EXPECT_EQ(buffer.Tail(), 0U);

  // 配置容量为 3，物理槽位为 4；Capacity() 保持原版语义。
  EXPECT_EQ(buffer.Capacity(), 4U);
}

TEST(CacheBufferTest, FillPreservesOrderUntilFull) {
  CacheBuffer<int> buffer(3);

  buffer.Fill(10);
  EXPECT_FALSE(buffer.Empty());
  EXPECT_FALSE(buffer.Full());
  EXPECT_EQ(buffer.Size(), 1U);
  EXPECT_EQ(buffer.Head(), 1U);
  EXPECT_EQ(buffer.Tail(), 1U);
  EXPECT_EQ(buffer.Front(), 10);
  EXPECT_EQ(buffer.Back(), 10);
  EXPECT_EQ(buffer.at(1), 10);

  buffer.Fill(20);
  buffer.Fill(30);
  EXPECT_TRUE(buffer.Full());
  EXPECT_EQ(buffer.Size(), 3U);
  EXPECT_EQ(buffer.Head(), 1U);
  EXPECT_EQ(buffer.Tail(), 3U);
  EXPECT_EQ(buffer.Front(), 10);
  EXPECT_EQ(buffer.Back(), 30);
  EXPECT_EQ(buffer.at(2), 20);
  EXPECT_EQ(buffer[3], 30);
}

TEST(CacheBufferTest, FullFillOverwritesOldestValue) {
  CacheBuffer<int> buffer(3);
  buffer.Fill(10);
  buffer.Fill(20);
  buffer.Fill(30);

  buffer.Fill(40);

  EXPECT_TRUE(buffer.Full());
  EXPECT_EQ(buffer.Size(), 3U);
  EXPECT_EQ(buffer.Head(), 2U);
  EXPECT_EQ(buffer.Tail(), 4U);
  EXPECT_EQ(buffer.Front(), 20);
  EXPECT_EQ(buffer.at(2), 20);
  EXPECT_EQ(buffer.at(3), 30);
  EXPECT_EQ(buffer.Back(), 40);
  EXPECT_EQ(buffer.at(4), 40);
}

TEST(CacheBufferTest, FusionCallbackReplacesStorage) {
  CacheBuffer<int> buffer(2);
  int fused_value = 0;
  int callback_calls = 0;
  buffer.SetFusionCallback([&](const int& value) {
    fused_value = value;
    ++callback_calls;
  });

  buffer.Fill(7);

  EXPECT_EQ(callback_calls, 1);
  EXPECT_EQ(fused_value, 7);
  EXPECT_TRUE(buffer.Empty());
  EXPECT_EQ(buffer.Size(), 0U);
}

TEST(CacheBufferTest, CopyMakesIndependentSnapshot) {
  CacheBuffer<int> source(3);
  source.Fill(1);
  source.Fill(2);

  CacheBuffer<int> copy(source);
  source.Fill(3);

  EXPECT_EQ(copy.Size(), 2U);
  EXPECT_EQ(copy.Front(), 1);
  EXPECT_EQ(copy.Back(), 2);
  EXPECT_EQ(source.Size(), 3U);
  EXPECT_EQ(source.Back(), 3);
}

TEST(CacheBufferTest, ZeroLogicalCapacityNeverStoresValues) {
  CacheBuffer<int> buffer(0);

  EXPECT_TRUE(buffer.Empty());
  EXPECT_TRUE(buffer.Full());
  EXPECT_EQ(buffer.Capacity(), 1U);
  EXPECT_EQ(buffer.Size(), 0U);

  buffer.Fill(42);

  EXPECT_TRUE(buffer.Empty());
  EXPECT_EQ(buffer.Size(), 0U);
  EXPECT_EQ(buffer.Tail(), 0U);
}

TEST(CacheBufferTest, ExternalMutexProtectsConcurrentFillAndRead) {
  CacheBuffer<int> buffer(8);
  std::atomic<bool> writer_done{false};
  std::atomic<bool> observed_decrease{false};

  std::thread writer([&] {
    for (int value = 1; value <= 10000; ++value) {
      std::lock_guard<std::mutex> lock(buffer.Mutex());
      buffer.Fill(value);
    }
    writer_done.store(true, std::memory_order_release);
  });

  std::thread reader([&] {
    int previous = 0;
    while (!writer_done.load(std::memory_order_acquire)) {
      std::lock_guard<std::mutex> lock(buffer.Mutex());
      if (!buffer.Empty()) {
        if (buffer.Back() < previous) {
          observed_decrease.store(true, std::memory_order_relaxed);
        }
        previous = buffer.Back();
      }
    }
  });

  writer.join();
  reader.join();

  EXPECT_FALSE(observed_decrease.load(std::memory_order_relaxed));
  EXPECT_EQ(buffer.Back(), 10000);
}

}  // namespace
}  // namespace data
}  // namespace cyber
