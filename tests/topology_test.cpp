#include "discovery/specific_manager/channel_manager.h"
#include "discovery/specific_manager/node_manager.h"

#include <memory>
#include <string>
#include <vector>

#include "gtest/gtest.h"

#include "discovery/topology_manager.h"
#include "node/node.h"

namespace cyber {
namespace discovery {
namespace {

config::RoleAttributes MakeNode(const std::string& name) {
  config::RoleAttributes attr;
  attr.host_name = "test-host";
  attr.host_ip = "127.0.0.1";
  attr.process_id = 1;
  attr.node_name = name;
  attr.node_id = common::GlobalData::RegisterNode(name);
  return attr;
}

config::RoleAttributes MakeEndpoint(const std::string& node,
                                    const std::string& channel,
                                    const std::uint64_t endpoint_id) {
  config::RoleAttributes attr = MakeNode(node);
  attr.channel_name = channel;
  attr.channel_id =
      common::GlobalData::RegisterChannel(channel);
  attr.id = endpoint_id;
  attr.message_type = "test.Message";
  return attr;
}

TEST(TopologyTest, NodeManagerTracksJoinLeaveAndListeners) {
  auto manager = std::make_shared<NodeManager>();
  const auto node = MakeNode("topology-node-manager");
  std::vector<config::ChangeMsg> changes;
  const auto connection = manager->AddChangeListener(
      [&](const config::ChangeMsg& message) {
        changes.emplace_back(message);
      });

  EXPECT_TRUE(manager->Join(node, config::ROLE_NODE));
  EXPECT_FALSE(manager->Join(node, config::ROLE_NODE));
  EXPECT_TRUE(manager->HasNode(node.node_name));

  std::vector<config::RoleAttributes> nodes;
  manager->GetNodes(&nodes);
  ASSERT_EQ(nodes.size(), 1U);
  EXPECT_EQ(nodes.front().node_name, node.node_name);

  ASSERT_EQ(changes.size(), 1U);
  EXPECT_EQ(changes.front().role_type, config::ROLE_NODE);
  EXPECT_EQ(changes.front().operate_type, config::OPT_JOIN);

  EXPECT_TRUE(manager->Leave(node, config::ROLE_NODE));
  EXPECT_FALSE(manager->HasNode(node.node_name));
  ASSERT_EQ(changes.size(), 2U);
  EXPECT_EQ(changes.back().operate_type, config::OPT_LEAVE);

  manager->RemoveChangeListener(connection);
  EXPECT_TRUE(manager->Join(node, config::ROLE_NODE));
  EXPECT_EQ(changes.size(), 2U);
}

TEST(TopologyTest, ChannelManagerTracksWritersReadersAndDirections) {
  auto manager = std::make_shared<ChannelManager>();
  const std::string channel = "/topology/direction";
  const auto writer =
      MakeEndpoint("writer-node", channel, 101);
  const auto reader =
      MakeEndpoint("reader-node", channel, 202);

  ASSERT_TRUE(manager->Join(writer, config::ROLE_WRITER));
  ASSERT_TRUE(manager->Join(reader, config::ROLE_READER));
  EXPECT_TRUE(manager->HasWriter(channel));
  EXPECT_TRUE(manager->HasReader(channel));
  EXPECT_FALSE(manager->Join(writer, config::ROLE_WRITER));

  std::vector<config::RoleAttributes> writers;
  std::vector<config::RoleAttributes> readers;
  manager->GetWritersOfChannel(channel, &writers);
  manager->GetReadersOfChannel(channel, &readers);
  ASSERT_EQ(writers.size(), 1U);
  ASSERT_EQ(readers.size(), 1U);
  EXPECT_EQ(writers.front().node_name, "writer-node");
  EXPECT_EQ(readers.front().node_name, "reader-node");

  std::string message_type;
  manager->GetMsgType(channel, &message_type);
  EXPECT_EQ(message_type, "test.Message");

  std::vector<config::RoleAttributes> upstream;
  std::vector<config::RoleAttributes> downstream;
  manager->GetUpstreamOfNode("reader-node", &upstream);
  manager->GetDownstreamOfNode("writer-node", &downstream);
  ASSERT_EQ(upstream.size(), 1U);
  ASSERT_EQ(downstream.size(), 1U);
  EXPECT_EQ(upstream.front().id, writer.id);
  EXPECT_EQ(downstream.front().id, reader.id);

  EXPECT_TRUE(manager->Leave(reader, config::ROLE_READER));
  EXPECT_FALSE(manager->HasReader(channel));
  EXPECT_TRUE(manager->HasWriter(channel));
}

TEST(TopologyTest, NodeInterfacesExposeRealPublisherSubscriberRelation) {
  const std::string channel = "/topology/node-relation";
  auto writer_node = CreateNode("topology-writer-node");
  auto reader_node = CreateNode("topology-reader-node");

  auto subscriber =
      reader_node->CreateSubscriber<int>(channel);
  ASSERT_NE(subscriber, nullptr);
  EXPECT_FALSE(subscriber->HasPublisher());

  auto publisher =
      writer_node->CreatePublisher<int>(channel);
  ASSERT_NE(publisher, nullptr);
  EXPECT_TRUE(publisher->HasSubscriber());
  EXPECT_TRUE(subscriber->HasPublisher());

  std::vector<config::RoleAttributes> subscribers;
  std::vector<config::RoleAttributes> publishers;
  publisher->GetSubscribers(&subscribers);
  subscriber->GetPublishers(&publishers);
  ASSERT_EQ(subscribers.size(), 1U);
  ASSERT_EQ(publishers.size(), 1U);
  EXPECT_EQ(subscribers.front().node_name, "topology-reader-node");
  EXPECT_EQ(publishers.front().node_name, "topology-writer-node");

  subscriber->Shutdown();
  EXPECT_FALSE(publisher->HasSubscriber());
  publisher->Shutdown();
  EXPECT_FALSE(subscriber->HasPublisher());
}

}  // namespace
}  // namespace discovery
}  // namespace cyber
