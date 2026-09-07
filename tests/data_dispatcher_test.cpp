#include "data/data_dispatcher.h"

#include <atomic>
#include <memory>

#include "gtest/gtest.h"

namespace cyber {
namespace data {
namespace {

TEST(DataDispatcherTest, WritesAllSubscriberBuffersBeforeNotify) {
  constexpr std::uint64_t kChannel = 9101;
  auto first_cache =
      std::make_shared<CacheBuffer<std::shared_ptr<int>>>(4);
  auto second_cache =
      std::make_shared<CacheBuffer<std::shared_ptr<int>>>(4);
  ChannelBuffer<int> first_view(kChannel, first_cache);
  ChannelBuffer<int> second_view(kChannel, second_cache);
  auto dispatcher = DataDispatcher<int>::Instance();

  dispatcher->AddBuffer(first_view);
  dispatcher->AddBuffer(second_view);

  std::atomic<int> notify_count{0};
  std::atomic<int> readable_count_at_notify{0};
  auto notifier = std::make_shared<Notifier>();
  notifier->callback = [&] {
    ++notify_count;
    std::shared_ptr<int> first;
    std::shared_ptr<int> second;
    if (first_view.Latest(first) && second_view.Latest(second)) {
      ++readable_count_at_notify;
    }
  };
  DataNotifier::Instance()->AddNotifier(kChannel, notifier);

  auto message = std::make_shared<int>(42);
  ASSERT_TRUE(dispatcher->Dispatch(kChannel, message));

  EXPECT_EQ(notify_count.load(), 1);
  EXPECT_EQ(readable_count_at_notify.load(), 1);

  std::shared_ptr<int> first;
  std::shared_ptr<int> second;
  ASSERT_TRUE(first_view.Latest(first));
  ASSERT_TRUE(second_view.Latest(second));
  EXPECT_EQ(first, message);
  EXPECT_EQ(second, message);
}

TEST(DataDispatcherTest, WithoutNotifierStillWritesBuffer) {
  constexpr std::uint64_t kChannel = 9102;
  auto cache = std::make_shared<CacheBuffer<std::shared_ptr<int>>>(2);
  ChannelBuffer<int> view(kChannel, cache);
  auto dispatcher = DataDispatcher<int>::Instance();
  dispatcher->AddBuffer(view);

  auto message = std::make_shared<int>(7);
  EXPECT_FALSE(dispatcher->Dispatch(kChannel, message));

  std::shared_ptr<int> latest;
  ASSERT_TRUE(view.Latest(latest));
  EXPECT_EQ(latest, message);
}

TEST(DataDispatcherTest, RejectsUnknownChannelAndNullMessage) {
  auto dispatcher = DataDispatcher<int>::Instance();

  EXPECT_FALSE(dispatcher->Dispatch(9199, std::make_shared<int>(1)));
  EXPECT_FALSE(dispatcher->Dispatch(9198, nullptr));
}

TEST(DataDispatcherTest, DropsExpiredSubscriberBuffers) {
  constexpr std::uint64_t kChannel = 9103;
  auto dispatcher = DataDispatcher<int>::Instance();

  {
    auto cache = std::make_shared<CacheBuffer<std::shared_ptr<int>>>(2);
    ChannelBuffer<int> view(kChannel, cache);
    dispatcher->AddBuffer(view);
  }

  // 缓存只被 DataDispatcher 用 weak_ptr 保存，view 离开作用域后已经失效。
  EXPECT_FALSE(dispatcher->Dispatch(kChannel, std::make_shared<int>(1)));
}

}  // namespace
}  // namespace data
}  // namespace cyber
