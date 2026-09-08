#include "blocker/blocker.h"

#include <memory>
#include <string>

#include "gtest/gtest.h"

#include "blocker/blocker_manager.h"

namespace cyber {
namespace blocker {
namespace {

struct TestMessage {
  int value = 0;
  std::string text;
};

TEST(BlockerTest, PublishesAndObservesLatestHistory) {
  Blocker<TestMessage> blocker(BlockerAttr(3, "/channel"));

  blocker.Publish(TestMessage{1, "first"});
  blocker.Publish(std::make_shared<TestMessage>(TestMessage{2, "second"}));
  blocker.Publish(TestMessage{3, "third"});

  ASSERT_FALSE(blocker.IsPublishedEmpty());
  ASSERT_TRUE(blocker.IsObservedEmpty());
  EXPECT_EQ(blocker.GetLatestPublishedPtr()->value, 3);

  blocker.Observe();
  ASSERT_FALSE(blocker.IsObservedEmpty());
  EXPECT_EQ(blocker.GetLatestObservedPtr()->value, 3);
  EXPECT_EQ(blocker.GetOldestObservedPtr()->value, 1);

  blocker.Publish(TestMessage{4, "fourth"});
  EXPECT_EQ(blocker.GetLatestPublishedPtr()->value, 4);
  EXPECT_EQ(blocker.GetOldestObservedPtr()->value, 1);
}

TEST(BlockerTest, CapacityDropsOldestPublishedMessages) {
  Blocker<int> blocker(BlockerAttr(2, "/capacity"));

  blocker.Publish(1);
  blocker.Publish(2);
  blocker.Publish(3);

  EXPECT_EQ(blocker.capacity(), 2U);
  EXPECT_EQ(*blocker.GetLatestPublishedPtr(), 3);
  blocker.Observe();
  EXPECT_EQ(*blocker.GetOldestObservedPtr(), 2);

  blocker.set_capacity(1);
  EXPECT_EQ(*blocker.GetLatestPublishedPtr(), 3);

  blocker.set_capacity(0);
  blocker.Publish(4);
  EXPECT_TRUE(blocker.IsPublishedEmpty());
}

TEST(BlockerTest, CallbackMayModifySubscriptionTable) {
  Blocker<int> blocker(BlockerAttr(4, "/callbacks"));
  int callback_calls = 0;

  ASSERT_TRUE(blocker.Subscribe(
      "reentrant",
      [&](const std::shared_ptr<int>&) {
        ++callback_calls;
        blocker.Unsubscribe("reentrant");
      }));

  blocker.Publish(1);
  blocker.Publish(2);

  EXPECT_EQ(callback_calls, 1);
  EXPECT_FALSE(blocker.Unsubscribe("reentrant"));
}

TEST(BlockerTest, RejectsDuplicateAndInvalidSubscriptions) {
  Blocker<int> blocker(BlockerAttr(4, "/invalid"));

  EXPECT_FALSE(blocker.Subscribe("", [](const std::shared_ptr<int>&) {}));
  EXPECT_FALSE(blocker.Subscribe("id", {}));
  EXPECT_TRUE(blocker.Subscribe("id", [](const std::shared_ptr<int>&) {}));
  EXPECT_FALSE(blocker.Subscribe("id", [](const std::shared_ptr<int>&) {}));
  EXPECT_TRUE(blocker.Unsubscribe("id"));
  EXPECT_FALSE(blocker.Unsubscribe("id"));
}

TEST(BlockerTest, ManagerSharesBlockerByChannelAndType) {
  auto manager = BlockerManager::Instance();
  const std::string channel = "/manager-blocker";
  manager->Reset();

  int received = 0;
  ASSERT_TRUE(manager->Subscribe<int>(
      channel, 3, "test-callback",
      [&](const std::shared_ptr<int>& message) {
        received = *message;
      }));
  ASSERT_TRUE(manager->Publish<int>(channel, 42));

  auto blocker = manager->GetBlocker<int>(channel);
  ASSERT_NE(blocker, nullptr);
  blocker->Observe();
  EXPECT_EQ(received, 42);
  EXPECT_EQ(*blocker->GetLatestObservedPtr(), 42);
  EXPECT_EQ(manager->GetBlocker<std::string>(channel), nullptr);
  EXPECT_EQ(manager->GetOrCreateBlocker<std::string>(
                BlockerAttr(channel)),
            nullptr);

  manager->Reset();
  EXPECT_EQ(manager->Size(), 0U);
}

}  // namespace
}  // namespace blocker
}  // namespace cyber
