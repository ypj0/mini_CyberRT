#include "data/channel_buffer.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "gtest/gtest.h"

namespace cyber {
namespace data {
namespace {

template <typename T>
using Buffer = CacheBuffer<std::shared_ptr<T>>;

template <typename T>
std::shared_ptr<Buffer<T>> MakeCache(const std::uint64_t capacity) {
  return std::make_shared<Buffer<T>>(capacity);
}

TEST(ChannelBufferTest, EmptyBufferReturnsFalse) {
  auto cache = MakeCache<int>(2);
  ChannelBuffer<int> channel(7, cache);
  std::uint64_t index = 0;
  auto message = std::make_shared<int>(-1);

  EXPECT_FALSE(channel.Fetch(&index, message));
  EXPECT_FALSE(channel.Latest(message));
  EXPECT_FALSE(channel.FetchMulti(1, nullptr));
  EXPECT_EQ(*message, -1);
  EXPECT_EQ(channel.channel_id(), 7U);
  EXPECT_EQ(channel.Buffer(), cache);
}

TEST(ChannelBufferTest, FetchUsesCallerOwnedCursor) {
  auto cache = MakeCache<int>(2);
  ChannelBuffer<int> channel(1, cache);
  std::uint64_t index = 0;
  std::shared_ptr<int> message;

  cache->Fill(std::make_shared<int>(10));
  ASSERT_TRUE(channel.Fetch(&index, message));
  EXPECT_EQ(*message, 10);
  EXPECT_EQ(index, 1U);

  // Fetch 不会自行递增游标。调用者递增后，当前已经消费完毕。
  ++index;
  ASSERT_FALSE(channel.Fetch(&index, message));
  EXPECT_EQ(*message, 10);
  EXPECT_EQ(index, 2U);

  cache->Fill(std::make_shared<int>(20));
  ASSERT_TRUE(channel.Fetch(&index, message));
  EXPECT_EQ(*message, 20);
  EXPECT_EQ(index, 2U);
}

TEST(ChannelBufferTest, SlowReaderJumpsToLatestAfterOverwrite) {
  auto cache = MakeCache<int>(2);
  ChannelBuffer<int> channel(2, cache);
  std::uint64_t index = 0;
  std::shared_ptr<int> message;

  cache->Fill(std::make_shared<int>(1));
  ASSERT_TRUE(channel.Fetch(&index, message));
  EXPECT_EQ(*message, 1);
  EXPECT_EQ(index, 1U);
  ++index;

  // 连续写入三条后，缓存只保留 3、4，原来的游标 2 已经落后。
  cache->Fill(std::make_shared<int>(2));
  cache->Fill(std::make_shared<int>(3));
  cache->Fill(std::make_shared<int>(4));

  ASSERT_TRUE(channel.Fetch(&index, message));
  EXPECT_EQ(*message, 4);
  EXPECT_EQ(index, 4U);
  ASSERT_NE(cache->Front(), nullptr);
  ASSERT_NE(cache->Back(), nullptr);
  EXPECT_EQ(*cache->Front(), 3);
  EXPECT_EQ(*cache->Back(), 4);
}

TEST(ChannelBufferTest, LatestDoesNotUseOrModifyCursor) {
  auto cache = MakeCache<int>(3);
  ChannelBuffer<int> channel(3, cache);
  std::shared_ptr<int> message;

  cache->Fill(std::make_shared<int>(1));
  cache->Fill(std::make_shared<int>(2));
  ASSERT_TRUE(channel.Latest(message));
  EXPECT_EQ(*message, 2);

  std::uint64_t index = 0;
  ASSERT_TRUE(channel.Latest(message));
  EXPECT_EQ(*message, 2);
  EXPECT_EQ(index, 0U);
}

TEST(ChannelBufferTest, FetchMultiAppendsNewestValues) {
  auto cache = MakeCache<int>(3);
  ChannelBuffer<int> channel(4, cache);
  cache->Fill(std::make_shared<int>(1));
  cache->Fill(std::make_shared<int>(2));
  cache->Fill(std::make_shared<int>(3));
  cache->Fill(std::make_shared<int>(4));

  std::vector<std::shared_ptr<int>> values;
  values.emplace_back(std::make_shared<int>(99));
  ASSERT_TRUE(channel.FetchMulti(10, &values));
  ASSERT_EQ(values.size(), 4U);
  EXPECT_EQ(*values[0], 99);
  EXPECT_EQ(*values[1], 2);
  EXPECT_EQ(*values[2], 3);
  EXPECT_EQ(*values[3], 4);

  const std::size_t old_size = values.size();
  EXPECT_TRUE(channel.FetchMulti(0, &values));
  EXPECT_EQ(values.size(), old_size);
}

TEST(ChannelBufferTest, ConsumersKeepIndependentIndexes) {
  auto cache = MakeCache<int>(4);
  ChannelBuffer<int> first_view(5, cache);
  ChannelBuffer<int> second_view(5, cache);
  std::uint64_t first_index = 0;
  std::uint64_t second_index = 0;
  std::shared_ptr<int> first_message;
  std::shared_ptr<int> second_message;

  cache->Fill(std::make_shared<int>(10));
  ASSERT_TRUE(first_view.Fetch(&first_index, first_message));
  ASSERT_TRUE(second_view.Fetch(&second_index, second_message));
  EXPECT_EQ(*first_message, 10);
  EXPECT_EQ(*second_message, 10);

  ++first_index;
  cache->Fill(std::make_shared<int>(20));

  ASSERT_TRUE(first_view.Fetch(&first_index, first_message));
  ASSERT_TRUE(second_view.Fetch(&second_index, second_message));
  EXPECT_EQ(*first_message, 20);
  EXPECT_EQ(*second_message, 10);
}

TEST(ChannelBufferTest, InvalidArgumentsAreRejected) {
  using Cache = Buffer<int>;
  ChannelBuffer<int> missing_buffer(
      6, static_cast<Cache*>(nullptr));
  std::uint64_t index = 0;
  std::shared_ptr<int> message;
  std::vector<std::shared_ptr<int>> values;

  EXPECT_FALSE(missing_buffer.Fetch(&index, message));
  EXPECT_FALSE(missing_buffer.Latest(message));
  EXPECT_FALSE(missing_buffer.FetchMulti(1, &values));
  EXPECT_EQ(missing_buffer.Buffer(), nullptr);

  auto cache = MakeCache<int>(2);
  ChannelBuffer<int> channel(7, cache);
  cache->Fill(std::make_shared<int>(1));

  EXPECT_FALSE(channel.Fetch(nullptr, message));
  EXPECT_FALSE(channel.FetchMulti(1, nullptr));
  index = 100;
  EXPECT_FALSE(channel.Fetch(&index, message));
  EXPECT_EQ(index, 100U);
}

TEST(ChannelBufferTest, LegacyRawPointerConstructorTakesOwnership) {
  auto channel = std::make_shared<ChannelBuffer<int>>(
      8, new Buffer<int>(2));

  ASSERT_NE(channel->Buffer(), nullptr);
  channel->Buffer()->Fill(std::make_shared<int>(11));

  std::uint64_t index = 0;
  std::shared_ptr<int> message;
  ASSERT_TRUE(channel->Fetch(&index, message));
  EXPECT_EQ(*message, 11);
}

TEST(ChannelBufferTest, LatestIsSafeDuringConcurrentFills) {
  auto cache = MakeCache<int>(4);
  ChannelBuffer<int> channel(9, cache);
  std::atomic<bool> writer_done{false};
  std::atomic<bool> observed_decrease{false};

  std::thread writer([&] {
    for (int value = 1; value <= 5000; ++value) {
      std::lock_guard<std::mutex> lock(cache->Mutex());
      cache->Fill(std::make_shared<int>(value));
    }
    writer_done.store(true, std::memory_order_release);
  });

  std::thread reader([&] {
    int previous = 0;
    while (!writer_done.load(std::memory_order_acquire)) {
      std::shared_ptr<int> message;
      if (channel.Latest(message)) {
        ASSERT_NE(message, nullptr);
        if (*message < previous) {
          observed_decrease.store(true, std::memory_order_relaxed);
        }
        previous = *message;
      }
    }
  });

  writer.join();
  reader.join();

  EXPECT_FALSE(observed_decrease.load(std::memory_order_relaxed));
  std::shared_ptr<int> final_message;
  ASSERT_TRUE(channel.Latest(final_message));
  EXPECT_EQ(*final_message, 5000);
}

}  // namespace
}  // namespace data
}  // namespace cyber
