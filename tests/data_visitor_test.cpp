#include "data/data_visitor.h"

#include <atomic>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace cyber {
namespace data {
namespace {

TEST(DataVisitorTest, SingleChannelFetchesAndAdvancesCursor) {
  constexpr std::uint64_t kChannel = 9201;
  DataVisitor<int> visitor(kChannel, 3);
  std::atomic<int> notify_count{0};
  visitor.RegisterNotifyCallback([&] { ++notify_count; });
  auto dispatcher = DataDispatcher<int>::Instance();

  auto first = std::make_shared<int>(10);
  ASSERT_TRUE(dispatcher->Dispatch(kChannel, first));
  EXPECT_EQ(notify_count.load(), 1);

  std::shared_ptr<int> received;
  ASSERT_TRUE(visitor.TryFetch(received));
  EXPECT_EQ(received, first);
  EXPECT_FALSE(visitor.TryFetch(received));

  auto second = std::make_shared<int>(20);
  ASSERT_TRUE(dispatcher->Dispatch(kChannel, second));
  ASSERT_TRUE(visitor.TryFetch(received));
  EXPECT_EQ(received, second);
  EXPECT_FALSE(visitor.TryFetch(received));
}

TEST(DataVisitorTest, TwoSubscribersShareMessageButKeepOwnProgress) {
  constexpr std::uint64_t kChannel = 9202;
  DataVisitor<int> first_visitor(kChannel, 3);
  DataVisitor<int> second_visitor(kChannel, 3);
  auto dispatcher = DataDispatcher<int>::Instance();

  auto first_message = std::make_shared<int>(1);
  ASSERT_TRUE(dispatcher->Dispatch(kChannel, first_message));

  std::shared_ptr<int> first_received;
  std::shared_ptr<int> second_received;
  ASSERT_TRUE(first_visitor.TryFetch(first_received));
  ASSERT_TRUE(second_visitor.TryFetch(second_received));
  EXPECT_EQ(first_received, first_message);
  EXPECT_EQ(second_received, first_message);

  // 只有第一个订阅者继续读取，第二个订阅者不需要跟着推进。
  auto second_message = std::make_shared<int>(2);
  ASSERT_TRUE(dispatcher->Dispatch(kChannel, second_message));
  ASSERT_TRUE(first_visitor.TryFetch(first_received));
  EXPECT_EQ(first_received, second_message);

  // 第一个订阅者先读完，不会改变第二个订阅者的进度；第二个仍然可以读到
  // 自己的那条消息，而不是被一起推进到“已消费”。
  ASSERT_TRUE(second_visitor.TryFetch(second_received));
  EXPECT_EQ(second_received, second_message);
  EXPECT_FALSE(second_visitor.TryFetch(second_received));
}

TEST(DataVisitorTest, TwoChannelVisitorUsesPrimaryChannelAsTrigger) {
  constexpr std::uint64_t kPrimaryChannel = 9301;
  constexpr std::uint64_t kSecondaryChannel = 9302;
  std::vector<VisitorConfig> configs{
      {kPrimaryChannel, 3},
      {kSecondaryChannel, 3},
  };
  DataVisitor<int, std::string> visitor(configs);
  std::atomic<int> notify_count{0};
  visitor.RegisterNotifyCallback([&] { ++notify_count; });

  // 次 Channel 更新只保存最新值，不触发融合，也不通知该访问者。
  EXPECT_FALSE(DataDispatcher<std::string>::Instance()->Dispatch(
      kSecondaryChannel, std::make_shared<std::string>("secondary-1")));
  EXPECT_EQ(notify_count.load(), 0);

  std::shared_ptr<int> first_message;
  std::shared_ptr<std::string> latest_secondary;
  EXPECT_FALSE(visitor.TryFetch(first_message, latest_secondary));

  // 主 Channel 到达后，融合次 Channel 的最新值并通知访问者。
  auto primary1 = std::make_shared<int>(1);
  ASSERT_TRUE(
      DataDispatcher<int>::Instance()->Dispatch(kPrimaryChannel, primary1));
  EXPECT_EQ(notify_count.load(), 1);
  ASSERT_TRUE(visitor.TryFetch(first_message, latest_secondary));
  EXPECT_EQ(first_message, primary1);
  EXPECT_EQ(*latest_secondary, "secondary-1");
  EXPECT_FALSE(visitor.TryFetch(first_message, latest_secondary));

  // 次 Channel 再次变化仍不产生新组合；下一次主 Channel 更新才使用新值。
  EXPECT_FALSE(DataDispatcher<std::string>::Instance()->Dispatch(
      kSecondaryChannel, std::make_shared<std::string>("secondary-2")));
  EXPECT_FALSE(visitor.TryFetch(first_message, latest_secondary));

  auto primary2 = std::make_shared<int>(2);
  ASSERT_TRUE(
      DataDispatcher<int>::Instance()->Dispatch(kPrimaryChannel, primary2));
  ASSERT_TRUE(visitor.TryFetch(first_message, latest_secondary));
  EXPECT_EQ(first_message, primary2);
  EXPECT_EQ(*latest_secondary, "secondary-2");
}

TEST(DataVisitorTest, FourChannelVisitorPortsAllLatestSpecialization) {
  constexpr std::uint64_t kChannel0 = 9400;
  constexpr std::uint64_t kChannel1 = 9401;
  constexpr std::uint64_t kChannel2 = 9402;
  constexpr std::uint64_t kChannel3 = 9403;
  std::vector<VisitorConfig> configs{
      {kChannel0, 2},
      {kChannel1, 2},
      {kChannel2, 2},
      {kChannel3, 2},
  };
  DataVisitor<int, int, int, int> visitor(configs);

  ASSERT_FALSE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel1, std::make_shared<int>(11)));
  ASSERT_FALSE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel2, std::make_shared<int>(12)));
  ASSERT_FALSE(DataDispatcher<int>::Instance()->Dispatch(
      kChannel3, std::make_shared<int>(13)));

  auto primary = std::make_shared<int>(10);
  ASSERT_TRUE(
      DataDispatcher<int>::Instance()->Dispatch(kChannel0, primary));

  std::shared_ptr<int> value0;
  std::shared_ptr<int> value1;
  std::shared_ptr<int> value2;
  std::shared_ptr<int> value3;
  ASSERT_TRUE(visitor.TryFetch(value0, value1, value2, value3));
  EXPECT_EQ(*value0, 10);
  EXPECT_EQ(*value1, 11);
  EXPECT_EQ(*value2, 12);
  EXPECT_EQ(*value3, 13);
}

TEST(DataVisitorTest, ThreeChannelVisitorPortsAllLatestSpecialization) {
  constexpr std::uint64_t kChannel0 = 9450;
  constexpr std::uint64_t kChannel1 = 9451;
  constexpr std::uint64_t kChannel2 = 9452;
  std::vector<VisitorConfig> configs{
      {kChannel0, 2},
      {kChannel1, 2},
      {kChannel2, 2},
  };
  DataVisitor<int, int, int> visitor(configs);
  auto dispatcher = DataDispatcher<int>::Instance();

  EXPECT_FALSE(dispatcher->Dispatch(kChannel1, std::make_shared<int>(11)));
  EXPECT_FALSE(dispatcher->Dispatch(kChannel2, std::make_shared<int>(12)));
  ASSERT_TRUE(dispatcher->Dispatch(kChannel0, std::make_shared<int>(10)));

  std::shared_ptr<int> value0;
  std::shared_ptr<int> value1;
  std::shared_ptr<int> value2;
  ASSERT_TRUE(visitor.TryFetch(value0, value1, value2));
  EXPECT_EQ(*value0, 10);
  EXPECT_EQ(*value1, 11);
  EXPECT_EQ(*value2, 12);
}

TEST(DataVisitorTest, RejectsIncompleteOrDuplicateConfiguration) {
  constexpr std::uint64_t kChannel = 9500;
  std::vector<VisitorConfig> too_few{{kChannel, 2}};
  EXPECT_THROW((DataVisitor<int, int>(too_few)), std::invalid_argument);

  std::vector<VisitorConfig> duplicate{
      {kChannel, 2},
      {kChannel, 2},
  };
  EXPECT_THROW((DataVisitor<int, int>(duplicate)), std::invalid_argument);
}

TEST(DataVisitorTest, DestructionReleasesBufferRegistration) {
  constexpr std::uint64_t kChannel = 9501;
  auto dispatcher = DataDispatcher<int>::Instance();

  {
    DataVisitor<int> visitor(kChannel, 2);
  }

  EXPECT_FALSE(dispatcher->Dispatch(kChannel, std::make_shared<int>(1)));
}

}  // namespace
}  // namespace data
}  // namespace cyber
