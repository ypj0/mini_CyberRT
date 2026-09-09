#include "common/global_data.h"

#include <cstdint>
#include <string>

#include "gtest/gtest.h"

#include "config/qos_profile.h"
#include "config/role_attributes.h"
#include "state.h"

namespace cyber {
namespace {

TEST(CommonInfrastructureTest, RoleAttributesHaveCMWAlignedDefaults) {
  config::RoleAttributes attributes;
  attributes.channel_name = "/test";
  attributes.node_name = "node";

  EXPECT_EQ(attributes.qos_profile.history,
            config::QosHistoryPolicy::kKeepLast);
  EXPECT_EQ(attributes.qos_profile.depth, 2U);
  EXPECT_EQ(attributes.qos_profile.reliability,
            config::QosReliabilityPolicy::kReliable);
  EXPECT_EQ(attributes.qos_profile.durability,
            config::QosDurabilityPolicy::kVolatile);
}

TEST(CommonInfrastructureTest, GlobalDataRegistersStableBidirectionalIds) {
  auto* global = common::GlobalData::Instance();
  ASSERT_NE(global, nullptr);
  EXPECT_EQ(common::GlobalData::Instance(false), global);
  EXPECT_FALSE(global->HostName().empty());
  EXPECT_FALSE(global->HostIp().empty());
  EXPECT_GT(global->ProcessId(), 0);

  const std::string channel = "/global-data-channel";
  const std::string node = "global-data-node";
  const std::string task = "global-data-task";

  const std::uint64_t first_channel =
      common::GlobalData::RegisterChannel(channel);
  const std::uint64_t second_channel =
      common::GlobalData::RegisterChannel(channel);
  EXPECT_EQ(first_channel, second_channel);
  EXPECT_EQ(common::GlobalData::GetChannelById(first_channel), channel);

  const std::uint64_t node_id = common::GlobalData::RegisterNode(node);
  EXPECT_EQ(common::GlobalData::RegisterNode(node), node_id);
  EXPECT_EQ(common::GlobalData::GetNodeById(node_id), node);

  const std::uint64_t task_id =
      common::GlobalData::RegisterTaskName(task);
  EXPECT_EQ(common::GlobalData::RegisterTaskName(task), task_id);
  EXPECT_EQ(common::GlobalData::GetTaskNameById(task_id), task);

  EXPECT_NE(common::GlobalData::RegisterNode("another-node"), node_id);
  EXPECT_EQ(common::GlobalData::GetNodeById(0), "");
}

TEST(CommonInfrastructureTest, StateTransitionsAreVisible) {
  SetState(STATE_UNINITIALIZED);
  EXPECT_FALSE(OK());
  EXPECT_FALSE(IsShutdown());

  SetState(STATE_INITIALIZED);
  EXPECT_TRUE(OK());
  EXPECT_FALSE(IsShutdown());

  SetState(STATE_SHUTTING_DOWN);
  EXPECT_FALSE(OK());
  EXPECT_TRUE(IsShutdown());

  SetState(STATE_SHUTDOWN);
  EXPECT_TRUE(IsShutdown());

  SetState(STATE_UNINITIALIZED);
}

}  // namespace
}  // namespace cyber
