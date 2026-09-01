#include "base/bounded_queue.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace cyber {
namespace base {
namespace {

TEST(BoundedQueueTest, RequiresInitialization) {
  BoundedQueue<int> queue;
  int value = 42;

  EXPECT_FALSE(queue.Enqueue(1));
  EXPECT_FALSE(queue.Dequeue(&value));
  EXPECT_EQ(value, 42);
  EXPECT_EQ(queue.Size(), 0);
}

TEST(BoundedQueueTest, PreservesFifoAndCapacity) {
  BoundedQueue<int> queue;
  ASSERT_TRUE(queue.Init(3));

  EXPECT_TRUE(queue.Enqueue(1));
  EXPECT_TRUE(queue.Enqueue(2));
  EXPECT_TRUE(queue.Enqueue(3));
  EXPECT_FALSE(queue.Enqueue(4));

  EXPECT_EQ(queue.Size(), 3);
  EXPECT_FALSE(queue.Empty());

  int value = 0;
  ASSERT_TRUE(queue.Dequeue(&value));
  EXPECT_EQ(value, 1);
  ASSERT_TRUE(queue.Dequeue(&value));
  EXPECT_EQ(value, 2);
  ASSERT_TRUE(queue.Dequeue(&value));
  EXPECT_EQ(value, 3);
  EXPECT_TRUE(queue.Empty());
}

TEST(BoundedQueueTest, FailedDequeueDoesNotModifyOutput) {
  BoundedQueue<int> queue;
  ASSERT_TRUE(queue.Init(2));

  int value = 99;
  EXPECT_FALSE(queue.Dequeue(&value));
  EXPECT_EQ(value, 99);
}

TEST(BoundedQueueTest, SupportsRvalueAndPhysicalWrapAround) {
  BoundedQueue<std::string> queue;
  ASSERT_TRUE(queue.Init(2));

  for (int iteration = 0; iteration < 20; ++iteration) {
    const std::string input = "value-" + std::to_string(iteration);
    ASSERT_TRUE(queue.Enqueue(std::string(input)));

    std::string output;
    ASSERT_TRUE(queue.Dequeue(&output));
    EXPECT_EQ(output, input);
  }
}

TEST(BoundedQueueTest, WaitDequeueWakesAfterCommit) {
  BoundedQueue<int> queue;
  ASSERT_TRUE(queue.Init(2, new BlockWaitStrategy()));

  std::atomic<bool> result{false};
  std::atomic<int> value{0};

  std::thread consumer([&] {
    int output = 0;
    result.store(queue.WaitDequeue(&output), std::memory_order_release);
    value.store(output, std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(10));
  ASSERT_TRUE(queue.Enqueue(7));
  consumer.join();

  EXPECT_TRUE(result.load(std::memory_order_acquire));
  EXPECT_EQ(value.load(std::memory_order_acquire), 7);
}

TEST(BoundedQueueTest, DequeueWakesProducerWaitingForSpace) {
  BoundedQueue<int> queue;
  ASSERT_TRUE(queue.Init(1, new TimeoutBlockWaitStrategy(1000)));
  ASSERT_TRUE(queue.Enqueue(1));

  std::atomic<bool> result{false};
  std::thread producer([&] {
    result.store(queue.WaitEnqueue(2), std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(10));

  int first = 0;
  ASSERT_TRUE(queue.Dequeue(&first));
  EXPECT_EQ(first, 1);
  producer.join();

  EXPECT_TRUE(result.load(std::memory_order_acquire));
  int second = 0;
  ASSERT_TRUE(queue.Dequeue(&second));
  EXPECT_EQ(second, 2);
}

TEST(BoundedQueueTest, BreakAllWaitReleasesWaiters) {
  BoundedQueue<int> queue;
  ASSERT_TRUE(queue.Init(2, new BlockWaitStrategy()));

  std::atomic<bool> result{true};
  std::thread consumer([&] {
    int output = 0;
    result.store(queue.WaitDequeue(&output), std::memory_order_release);
  });

  std::this_thread::sleep_for(std::chrono::milliseconds(10));
  queue.BreakAllWait();
  consumer.join();

  EXPECT_FALSE(result.load(std::memory_order_acquire));
}

TEST(BoundedQueueTest, ConcurrentProducersAndConsumersPreserveEveryValue) {
  constexpr int kProducerCount = 4;
  constexpr int kConsumerCount = 4;
  constexpr int kValuesPerProducer = 200;
  constexpr int kValueCount = kProducerCount * kValuesPerProducer;

  BoundedQueue<int> queue;
  ASSERT_TRUE(queue.Init(32, new BusySpinWaitStrategy()));

  std::vector<int> observed(kValueCount, 0);
  std::atomic<int> consumed{0};
  std::vector<std::thread> threads;

  for (int producer_id = 0; producer_id < kProducerCount; ++producer_id) {
    threads.emplace_back([&, producer_id] {
      for (int i = 0; i < kValuesPerProducer; ++i) {
        const int value = producer_id * kValuesPerProducer + i;
        while (!queue.WaitEnqueue(value)) {
          std::this_thread::yield();
        }
      }
    });
  }

  for (int consumer_id = 0; consumer_id < kConsumerCount; ++consumer_id) {
    threads.emplace_back([&] {
      while (consumed.load(std::memory_order_acquire) < kValueCount) {
        int value = 0;
        if (queue.WaitDequeue(&value)) {
          observed[value] += 1;
          consumed.fetch_add(1, std::memory_order_release);
        } else {
          break;
        }
      }
    });
  }

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (consumed.load(std::memory_order_acquire) < kValueCount &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::yield();
  }

  queue.BreakAllWait();
  for (auto& thread : threads) {
    thread.join();
  }

  ASSERT_EQ(consumed.load(std::memory_order_acquire), kValueCount);
  for (int value = 0; value < kValueCount; ++value) {
    ASSERT_EQ(observed[value], 1) << "value=" << value;
  }
}

}  // namespace
}  // namespace base
}  // namespace cyber
