#include "transport/transport.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "message/raw_message.h"
#include "transport/shm/shm_segment.h"

namespace cyber {
namespace transport {
namespace {

using namespace std::chrono_literals;

config::RoleAttributes MakeAttributes(const std::string& channel) {
  config::RoleAttributes attributes;
  attributes.channel_name = channel;
  attributes.channel_id =
      common::GlobalData::RegisterChannel(channel);
  attributes.node_name = "hybrid-test-node";
  attributes.node_id =
      common::GlobalData::RegisterNode(attributes.node_name);
  return attributes;
}

TEST(HybridTransportTest, DeliversEachMessageOnlyOnceAcrossBackends) {
  const std::string channel =
      "/hybrid/dedup-" + std::to_string(::getpid());
  const auto attributes = MakeAttributes(channel);

  std::atomic<int> count{0};
  std::mutex mutex;
  std::condition_variable ready;
  auto receiver =
      Transport::Instance()->CreateReceiver<message::RawMessage>(
          attributes,
          [&](const std::shared_ptr<message::RawMessage>&,
              const MessageInfo&,
              const config::RoleAttributes&) {
            count.fetch_add(1, std::memory_order_acq_rel);
            ready.notify_all();
          },
          config::OptionalMode::kHybrid);
  ASSERT_NE(receiver, nullptr);
  receiver->Enable();

  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          attributes, config::OptionalMode::kHybrid);
  ASSERT_NE(transmitter, nullptr);
  ASSERT_TRUE(transmitter->Transmit(
      std::make_shared<message::RawMessage>("hybrid")));

  {
    std::unique_lock<std::mutex> lock(mutex);
    ASSERT_TRUE(ready.wait_for(
        lock, 2s,
        [&] {
          return count.load(std::memory_order_acquire) > 0;
        }));
  }
  // 给可能较晚到达的 SHM/RTPS 副本留出时间；去重层必须继续拦截它们。
  std::this_thread::sleep_for(100ms);
  EXPECT_EQ(count.load(std::memory_order_acquire), 1);

  receiver->Disable();
  transmitter->Disable();
  shm::RemoveSegment<message::RawMessage>(attributes.channel_id);
}

}  // namespace
}  // namespace transport
}  // namespace cyber
