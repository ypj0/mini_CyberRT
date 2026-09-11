#include "node/node.h"

#include <atomic>
#include <memory>
#include <string>

#include "gtest/gtest.h"

#include "init.h"

namespace cyber {
namespace {

TEST(NodeTest, CreatesNodeAndChannelEndpoints) {
  auto node = CreateNode("node-test");
  ASSERT_NE(node, nullptr);
  EXPECT_EQ(node->Name(), "node-test");
  EXPECT_EQ(CreateNode(""), nullptr);

  auto publisher = node->CreatePublisher<std::string>("/node/channel");
  ASSERT_NE(publisher, nullptr);
  EXPECT_TRUE(publisher->IsInit());
  EXPECT_EQ(publisher->GetChannelName(), "/node/channel");
  EXPECT_GT(publisher->ChannelId(), 0U);

  auto subscriber =
      node->CreateSubscriber<std::string>("/node/channel");
  ASSERT_NE(subscriber, nullptr);
  EXPECT_TRUE(subscriber->IsInit());
  EXPECT_NE(node->GetSubscriber<std::string>("/node/channel"), nullptr);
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

  auto subscriber = subscriber_node->CreateSubscriber<std::string>(
      subscriber_attr,
      [&](const std::shared_ptr<std::string>& message) {
        ++callback_count;
        callback_message = *message;
      });
  ASSERT_NE(subscriber, nullptr);
  EXPECT_LT(subscriber->GetDelaySec(), 0.0);

  auto publisher =
      publisher_node->CreatePublisher<std::string>(channel);
  ASSERT_NE(publisher, nullptr);

  ASSERT_TRUE(publisher->Publish(std::string("one")));
  ASSERT_TRUE(publisher->Publish(std::string("two")));
  ASSERT_TRUE(publisher->Publish(std::string("three")));
  EXPECT_EQ(callback_count.load(), 3);
  EXPECT_EQ(callback_message, "three");

  EXPECT_TRUE(subscriber->HasReceived());
  EXPECT_TRUE(subscriber->Empty());
  subscriber->Observe();
  EXPECT_FALSE(subscriber->Empty());
  EXPECT_EQ(*subscriber->GetLatestObserved(), "three");
  EXPECT_EQ(*subscriber->GetOldestObserved(), "two");
  EXPECT_GE(subscriber->GetDelaySec(), 0.0);

  subscriber_node->ClearData();
  EXPECT_TRUE(subscriber->Empty());
  EXPECT_FALSE(subscriber->HasReceived());
}

TEST(NodeTest, SubscriberWithoutCallbackStillStoresData) {
  auto node = CreateNode("observe-node");
  const std::string channel = "/node/observe";
  auto subscriber = node->CreateSubscriber<int>(channel);
  auto publisher = node->CreatePublisher<int>(channel);

  ASSERT_NE(subscriber, nullptr);
  ASSERT_NE(publisher, nullptr);
  ASSERT_TRUE(publisher->Publish(11));

  subscriber->Observe();
  ASSERT_NE(subscriber->GetLatestObserved(), nullptr);
  EXPECT_EQ(*subscriber->GetLatestObserved(), 11);
}

TEST(NodeTest, RejectsDuplicateSubscriberOnSameNode) {
  auto node = CreateNode("duplicate-node");
  const std::string channel = "/node/duplicate";

  auto first = node->CreateSubscriber<int>(channel);
  auto second = node->CreateSubscriber<int>(channel);

  EXPECT_NE(first, nullptr);
  EXPECT_EQ(second, nullptr);
}

TEST(NodeTest, ShutdownStopsSendAndReceive) {
  auto node = CreateNode("shutdown-node");
  const std::string channel = "/node/shutdown";
  int calls = 0;
  auto subscriber = node->CreateSubscriber<int>(
      channel, [&](const std::shared_ptr<int>&) { ++calls; });
  auto publisher = node->CreatePublisher<int>(channel);

  ASSERT_TRUE(publisher->Publish(1));
  EXPECT_EQ(calls, 1);

  subscriber->Shutdown();
  EXPECT_FALSE(publisher->Publish(2));
  EXPECT_EQ(calls, 1);
  EXPECT_FALSE(publisher->Publish(3));

  publisher->Shutdown();
  EXPECT_FALSE(publisher->Publish(4));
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
