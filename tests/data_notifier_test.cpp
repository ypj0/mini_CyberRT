#include "data/data_notifier.h"

#include <atomic>
#include <memory>

#include "gtest/gtest.h"

namespace cyber {
namespace data {
namespace {

TEST(DataNotifierTest, CallbackCanRegisterAnotherNotifier) {
  constexpr std::uint64_t kChannel = 9001;
  auto notifier = DataNotifier::Instance();
  auto first = std::make_shared<Notifier>();
  auto second = std::make_shared<Notifier>();
  std::atomic<int> first_calls{0};
  std::atomic<int> second_calls{0};

  first->callback = [&] {
    ++first_calls;
    // Notify 在锁外执行回调，因此这里再次修改通知列表不会死锁。
    notifier->AddNotifier(kChannel, second);
  };
  second->callback = [&] { ++second_calls; };

  notifier->AddNotifier(kChannel, first);

  EXPECT_TRUE(notifier->Notify(kChannel));
  EXPECT_EQ(first_calls.load(), 1);
  EXPECT_EQ(second_calls.load(), 0);

  EXPECT_TRUE(notifier->Notify(kChannel));
  EXPECT_EQ(first_calls.load(), 2);
  EXPECT_EQ(second_calls.load(), 1);
}

TEST(DataNotifierTest, RemovesNotificationsAndIgnoresNull) {
  constexpr std::uint64_t kChannel = 9002;
  auto notifier = DataNotifier::Instance();
  auto callback_owner = std::make_shared<Notifier>();
  int calls = 0;
  callback_owner->callback = [&] { ++calls; };

  notifier->AddNotifier(kChannel, nullptr);
  EXPECT_FALSE(notifier->Notify(kChannel));

  notifier->AddNotifier(kChannel, callback_owner);
  EXPECT_TRUE(notifier->Notify(kChannel));
  EXPECT_EQ(calls, 1);

  notifier->RemoveNotifier(kChannel, callback_owner);
  EXPECT_FALSE(notifier->Notify(kChannel));
  EXPECT_EQ(calls, 1);
}

}  // namespace
}  // namespace data
}  // namespace cyber
