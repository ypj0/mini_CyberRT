#include "transport/transport.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "gtest/gtest.h"

namespace cyber {
namespace transport {
namespace {

config::RoleAttributes MakeAttributes(const std::string& channel) {
  config::RoleAttributes attributes;
  attributes.channel_name = channel;
  attributes.channel_id =
      common::GlobalData::RegisterChannel(channel);
  attributes.node_name = "transport-test";
  attributes.node_id =
      common::GlobalData::RegisterNode(attributes.node_name);
  return attributes;
}

TEST(InProcessTransportTest, DeliversMessagesAndMetadata) {
  const auto attributes = MakeAttributes("/transport/basic");
  auto* factory = Transport::Instance();

  std::shared_ptr<std::string> received;
  MessageInfo received_info;
  config::RoleAttributes receiver_attributes;

  auto receiver = factory->CreateReceiver<std::string>(
      attributes,
      [&](const std::shared_ptr<std::string>& message,
          const MessageInfo& info,
          const config::RoleAttributes& attr) {
        received = message;
        received_info = info;
        receiver_attributes = attr;
      },
      config::OptionalMode::kIntraProcess);
  ASSERT_NE(receiver, nullptr);
  receiver->Enable();

  auto transmitter =
      factory->CreateTransmitter<std::string>(
          attributes, config::OptionalMode::kIntraProcess);
  ASSERT_NE(transmitter, nullptr);

  const auto first = std::make_shared<std::string>("first");
  const auto second = std::make_shared<std::string>("second");
  ASSERT_TRUE(transmitter->Transmit(first));
  EXPECT_EQ(received, first);
  EXPECT_EQ(received_info.seq_num(), 1U);
  EXPECT_EQ(received_info.sender_id(),
            transmitter->id().HashValue());
  EXPECT_EQ(receiver_attributes.channel_name,
            attributes.channel_name);

  ASSERT_TRUE(transmitter->Transmit(second));
  EXPECT_EQ(received, second);
  EXPECT_EQ(received_info.seq_num(), 2U);
}

TEST(InProcessTransportTest, SupportsMultipleReceiversAndDisable) {
  const auto attributes = MakeAttributes("/transport/fanout");
  auto* factory = Transport::Instance();
  std::atomic<int> first_count{0};
  std::atomic<int> second_count{0};

  auto first = factory->CreateReceiver<int>(
      attributes,
      [&](const std::shared_ptr<int>&,
          const MessageInfo&, const config::RoleAttributes&) {
        ++first_count;
      },
      config::OptionalMode::kIntraProcess);
  auto second = factory->CreateReceiver<int>(
      attributes,
      [&](const std::shared_ptr<int>&,
          const MessageInfo&, const config::RoleAttributes&) {
        ++second_count;
      },
      config::OptionalMode::kIntraProcess);
  first->Enable();
  second->Enable();

  auto transmitter = factory->CreateTransmitter<int>(
      attributes, config::OptionalMode::kIntraProcess);
  ASSERT_TRUE(transmitter->Transmit(std::make_shared<int>(1)));
  EXPECT_EQ(first_count.load(), 1);
  EXPECT_EQ(second_count.load(), 1);

  second->Disable();
  ASSERT_TRUE(transmitter->Transmit(std::make_shared<int>(2)));
  EXPECT_EQ(first_count.load(), 2);
  EXPECT_EQ(second_count.load(), 1);

  transmitter->Disable();
  EXPECT_FALSE(transmitter->Transmit(std::make_shared<int>(3)));
}

TEST(InProcessTransportTest, IsolatesChannelsAndMessageTypes) {
  const auto first_attributes =
      MakeAttributes("/transport/channel-a");
  const auto second_attributes =
      MakeAttributes("/transport/channel-b");
  auto* factory = Transport::Instance();
  std::atomic<int> calls{0};

  auto receiver = factory->CreateReceiver<int>(
      first_attributes,
      [&](const std::shared_ptr<int>&,
          const MessageInfo&, const config::RoleAttributes&) {
        ++calls;
      },
      config::OptionalMode::kIntraProcess);
  receiver->Enable();

  auto other_channel =
      factory->CreateTransmitter<int>(
          second_attributes,
          config::OptionalMode::kIntraProcess);
  EXPECT_FALSE(other_channel->Transmit(std::make_shared<int>(1)));
  EXPECT_EQ(calls.load(), 0);

  auto other_type =
      factory->CreateTransmitter<std::string>(
          first_attributes, config::OptionalMode::kIntraProcess);
  EXPECT_FALSE(other_type->Transmit(
      std::make_shared<std::string>("wrong type")));
  EXPECT_EQ(calls.load(), 0);
}

TEST(InProcessTransportTest, DoesNotRetainDestroyedReceivers) {
  const auto attributes =
      MakeAttributes("/transport/receiver-lifetime");
  auto* factory = Transport::Instance();
  std::atomic<int> calls{0};

  {
    auto receiver = factory->CreateReceiver<int>(
        attributes,
        [&](const std::shared_ptr<int>&,
            const MessageInfo&, const config::RoleAttributes&) {
          ++calls;
        },
        config::OptionalMode::kIntraProcess);
    receiver->Enable();
  }

  auto transmitter = factory->CreateTransmitter<int>(
      attributes, config::OptionalMode::kIntraProcess);
  EXPECT_FALSE(transmitter->Transmit(std::make_shared<int>(1)));
  EXPECT_EQ(calls.load(), 0);
}

TEST(InProcessTransportTest, RejectsUnsupportedBackendsAndInvalidInput) {
  const auto attributes = MakeAttributes("/transport/invalid");
  auto* factory = Transport::Instance();

  EXPECT_EQ(factory->CreateTransmitter<int>(
                attributes,
                static_cast<config::OptionalMode>(99)),
            nullptr);

  config::RoleAttributes invalid = attributes;
  invalid.channel_id = 0;
  EXPECT_EQ(factory->CreateTransmitter<int>(
                invalid, config::OptionalMode::kIntraProcess),
            nullptr);

  EXPECT_EQ(factory->CreateReceiver<int>(
                attributes, {}, config::OptionalMode::kIntraProcess),
            nullptr);
}

}  // namespace
}  // namespace transport
}  // namespace cyber
