#include "node/node.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "init.h"
#include "message/raw_message.h"

namespace cyber {
namespace {

bool WaitUntil(
    const std::atomic<int>& condition, const int expected) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (condition.load(std::memory_order_acquire) < expected &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return condition.load(std::memory_order_acquire) >= expected;
}

TEST(NodeTest, CreatesNodeAndChannelEndpoints) {
  auto node = CreateNode("node-test");
  ASSERT_NE(node, nullptr);
  EXPECT_EQ(node->Name(), "node-test");
  EXPECT_EQ(CreateNode(""), nullptr);

  auto publisher =
      node->CreatePublisher<message::RawMessage>("/node/channel");
  ASSERT_NE(publisher, nullptr);
  EXPECT_TRUE(publisher->IsInit());
  EXPECT_EQ(publisher->GetChannelName(), "/node/channel");
  EXPECT_GT(publisher->ChannelId(), 0U);

  auto subscriber =
      node->CreateSubscriber<message::RawMessage>("/node/channel");
  ASSERT_NE(subscriber, nullptr);
  EXPECT_TRUE(subscriber->IsInit());
  EXPECT_NE(
      node->GetSubscriber<message::RawMessage>("/node/channel"),
      nullptr);
  EXPECT_EQ(node->GetSubscriber<int>("/node/channel"), nullptr);
}

TEST(NodeTest, PublishesToSubscriberAndKeepsObservedHistory) {
  auto publisher_node = CreateNode("publisher-node");
  auto subscriber_node = CreateNode("subscriber-node");
  const std::string channel = "/node/publish";

  std::atomic<int> callback_count{0};
  std::string callback_message;
  config::RoleAttributes subscriber_attr;
  subscriber_attr.channel_name = channel;
  subscriber_attr.qos_profile.depth = 2;

  auto subscriber =
      subscriber_node->CreateSubscriber<message::RawMessage>(
      subscriber_attr,
      [&](const std::shared_ptr<message::RawMessage>& message) {
        ++callback_count;
        callback_message = message->message;
      });
  ASSERT_NE(subscriber, nullptr);
  EXPECT_LT(subscriber->GetDelaySec(), 0.0);

  auto publisher =
      publisher_node->CreatePublisher<message::RawMessage>(channel);
  ASSERT_NE(publisher, nullptr);

  // Fast DDS 发现异步完成。先发送 warm-up 直到唯一端点匹配，再清理数据和
  // 计数器，后续验证就不受发现延迟影响。
  const auto discovery_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (callback_count.load(std::memory_order_acquire) == 0 &&
         std::chrono::steady_clock::now() < discovery_deadline) {
    (void)publisher->Publish(message::RawMessage("warmup"));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_GT(callback_count.load(std::memory_order_acquire), 0);
  const int callbacks_before_messages =
      callback_count.load(std::memory_order_acquire);

  ASSERT_TRUE(publisher->Publish(message::RawMessage("one")));
  ASSERT_TRUE(publisher->Publish(message::RawMessage("two")));
  ASSERT_TRUE(publisher->Publish(message::RawMessage("three")));
  ASSERT_TRUE(WaitUntil(callback_count,
                        callbacks_before_messages + 3));
  EXPECT_GE(callback_count.load(), callbacks_before_messages + 3);
  EXPECT_EQ(callback_message, "three");

  EXPECT_TRUE(subscriber->HasReceived());
  EXPECT_TRUE(subscriber->Empty());
  subscriber->Observe();
  EXPECT_FALSE(subscriber->Empty());
  EXPECT_EQ(subscriber->GetLatestObserved()->message, "three");
  EXPECT_EQ(subscriber->GetOldestObserved()->message, "two");
  EXPECT_GE(subscriber->GetDelaySec(), 0.0);

  subscriber_node->ClearData();
  EXPECT_TRUE(subscriber->Empty());
  EXPECT_FALSE(subscriber->HasReceived());
}

TEST(NodeTest, SubscriberWithoutCallbackStillStoresData) {
  auto node = CreateNode("observe-node");
  const std::string channel = "/node/observe";
  auto subscriber =
      node->CreateSubscriber<message::RawMessage>(channel);
  auto publisher =
      node->CreatePublisher<message::RawMessage>(channel);

  ASSERT_NE(subscriber, nullptr);
  ASSERT_NE(publisher, nullptr);
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (!subscriber->HasReceived() &&
         std::chrono::steady_clock::now() < deadline) {
    (void)publisher->Publish(message::RawMessage("11"));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(subscriber->HasReceived());

  subscriber->Observe();
  ASSERT_NE(subscriber->GetLatestObserved(), nullptr);
  EXPECT_EQ(subscriber->GetLatestObserved()->message, "11");
}

TEST(NodeTest, RejectsDuplicateSubscriberOnSameNode) {
  auto node = CreateNode("duplicate-node");
  const std::string channel = "/node/duplicate";

  auto first =
      node->CreateSubscriber<message::RawMessage>(channel);
  auto second =
      node->CreateSubscriber<message::RawMessage>(channel);

  EXPECT_NE(first, nullptr);
  EXPECT_EQ(second, nullptr);
}

TEST(NodeTest, ShutdownStopsSendAndReceive) {
  auto node = CreateNode("shutdown-node");
  const std::string channel = "/node/shutdown";
  std::atomic<int> calls{0};
  auto subscriber =
      node->CreateSubscriber<message::RawMessage>(
          channel,
          [&](const std::shared_ptr<message::RawMessage>&) {
            ++calls;
          });
  auto publisher =
      node->CreatePublisher<message::RawMessage>(channel);

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (calls.load(std::memory_order_acquire) == 0 &&
         std::chrono::steady_clock::now() < deadline) {
    (void)publisher->Publish(message::RawMessage("1"));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_GT(calls.load(std::memory_order_acquire), 0);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  calls.store(0, std::memory_order_release);

  subscriber->Shutdown();
  (void)publisher->Publish(message::RawMessage("2"));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  EXPECT_EQ(calls.load(std::memory_order_acquire), 0);

  publisher->Shutdown();
  EXPECT_FALSE(publisher->Publish(message::RawMessage("4")));
}

TEST(NodeTest, InitSetsProcessState) {
  SetState(STATE_UNINITIALIZED);
  EXPECT_TRUE(Init("node-test"));
  EXPECT_TRUE(OK());
  EXPECT_TRUE(Init("node-test"));

  Clear();
  EXPECT_TRUE(IsShutdown());
  SetState(STATE_UNINITIALIZED);
}

}  // namespace
}  // namespace cyber
