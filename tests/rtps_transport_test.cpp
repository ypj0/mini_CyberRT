#include "transport/transport.h"

#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "message/raw_message.h"

namespace cyber {
namespace transport {
namespace {

config::RoleAttributes MakeRtpsAttributes(const std::string& channel,
                                          const std::uint64_t endpoint_id) {
  config::RoleAttributes attributes;
  attributes.channel_name = channel;
  attributes.channel_id =
      common::GlobalData::RegisterChannel(channel);
  attributes.node_name = "rtps-test";
  attributes.node_id =
      common::GlobalData::RegisterNode(attributes.node_name);
  attributes.id = endpoint_id;
  attributes.qos_profile.depth = 4;
  attributes.qos_profile.reliability =
      config::QosReliabilityPolicy::kReliable;
  attributes.qos_profile.durability =
      config::QosDurabilityPolicy::kVolatile;
  return attributes;
}

bool ReadExact(const int descriptor, void* output,
               const std::size_t size) {
  auto* bytes = static_cast<char*>(output);
  std::size_t offset = 0;
  while (offset < size) {
    const ssize_t count =
        ::read(descriptor, bytes + offset, size - offset);
    if (count <= 0) {
      return false;
    }
    offset += static_cast<std::size_t>(count);
  }
  return true;
}

TEST(RtpsTransportTest, DeliversBetweenProcesses) {
  const std::string channel =
      "/rtps/cross-process-" + std::to_string(::getpid());
  const auto receiver_attrs =
      MakeRtpsAttributes(channel, 7001);
  const auto transmitter_attrs =
      MakeRtpsAttributes(channel, 7002);
  int ready_pipe[2]{};
  int result_pipe[2]{};
  ASSERT_EQ(::pipe(ready_pipe), 0);
  ASSERT_EQ(::pipe(result_pipe), 0);

  // 该测试放在本文件首位，fork 时当前进程尚未创建 Fast DDS 线程。
  const pid_t child = ::fork();
  ASSERT_GE(child, 0);

  if (child == 0) {
    ::close(ready_pipe[0]);
    ::close(result_pipe[0]);

    std::atomic<bool> received{false};
    auto receiver =
        Transport::Instance()->CreateReceiver<message::RawMessage>(
            receiver_attrs,
            [&](const std::shared_ptr<message::RawMessage>& message,
                const MessageInfo&, const config::RoleAttributes&) {
              if (message->message == "fastdds-cross-process") {
                const std::uint32_t marker = 0x52545053U;
                (void)::write(result_pipe[1], &marker, sizeof(marker));
                received.store(true, std::memory_order_release);
              }
            },
            config::OptionalMode::kRtps);
    if (receiver == nullptr) {
      _exit(2);
    }
    receiver->Enable();
    const char ready = 'R';
    (void)::write(ready_pipe[1], &ready, 1);

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!received.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    receiver->Disable();
    _exit(received.load() ? 0 : 3);
  }

  ::close(ready_pipe[1]);
  ::close(result_pipe[1]);
  char ready = 0;
  ASSERT_TRUE(ReadExact(ready_pipe[0], &ready, 1));
  ASSERT_EQ(ready, 'R');

  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          transmitter_attrs, config::OptionalMode::kRtps);
  ASSERT_NE(transmitter, nullptr);

  std::uint32_t marker = 0;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (std::chrono::steady_clock::now() < deadline) {
    (void)transmitter->Transmit(
        std::make_shared<message::RawMessage>(
            "fastdds-cross-process"));

    pollfd descriptor{};
    descriptor.fd = result_pipe[0];
    descriptor.events = POLLIN;
    if (::poll(&descriptor, 1, 25) > 0 &&
        (descriptor.revents & POLLIN) != 0) {
      ASSERT_TRUE(ReadExact(result_pipe[0], &marker, sizeof(marker)));
      break;
    }
  }

  EXPECT_EQ(marker, 0x52545053U);
  int status = 0;
  ASSERT_EQ(::waitpid(child, &status, 0), child);
  EXPECT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 0);

  transmitter->Disable();
  ::close(ready_pipe[0]);
  ::close(result_pipe[0]);
}

TEST(RtpsTransportTest, DeliversPayloadAndMetadataInProcess) {
  const std::string channel =
      "/rtps/in-process-" + std::to_string(::getpid());
  const auto receiver_attrs =
      MakeRtpsAttributes(channel, 7101);
  const auto transmitter_attrs =
      MakeRtpsAttributes(channel, 7102);

  std::atomic<bool> received{false};
  std::string received_text;
  MessageInfo received_info;
  std::mutex result_mutex;

  auto receiver =
      Transport::Instance()->CreateReceiver<message::RawMessage>(
          receiver_attrs,
          [&](const std::shared_ptr<message::RawMessage>& message,
              const MessageInfo& info,
              const config::RoleAttributes&) {
            std::lock_guard<std::mutex> lock(result_mutex);
            received_text = message->message;
            received_info = info;
            received.store(true, std::memory_order_release);
          },
          config::OptionalMode::kRtps);
  ASSERT_NE(receiver, nullptr);
  receiver->Enable();

  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          transmitter_attrs, config::OptionalMode::kRtps);
  ASSERT_NE(transmitter, nullptr);

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  std::uint64_t attempts = 0;
  MessageInfo outgoing_info;
  outgoing_info.set_seq_num(4242);
  while (!received.load(std::memory_order_acquire) &&
         std::chrono::steady_clock::now() < deadline) {
    ++attempts;
    ASSERT_TRUE(transmitter->Transmit(
        std::make_shared<message::RawMessage>("fastdds-in-process"),
        outgoing_info));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  ASSERT_TRUE(received.load(std::memory_order_acquire));
  {
    std::lock_guard<std::mutex> lock(result_mutex);
    EXPECT_EQ(received_text, "fastdds-in-process");
    EXPECT_EQ(received_info.seq_num(), 4242U);
    EXPECT_EQ(received_info.sender_id(),
              transmitter->id().HashValue());
  }
  EXPECT_GT(attempts, 0U);

  receiver->Disable();
  transmitter->Disable();
}

TEST(RtpsTransportTest, SharesReaderAcrossReceiversOnSameTopic) {
  const std::string channel =
      "/rtps/fanout-" + std::to_string(::getpid());
  const auto receiver_attrs =
      MakeRtpsAttributes(channel, 7201);
  const auto second_receiver_attrs =
      MakeRtpsAttributes(channel, 7202);
  const auto transmitter_attrs =
      MakeRtpsAttributes(channel, 7203);
  std::atomic<int> first_count{0};
  std::atomic<int> second_count{0};

  auto first = Transport::Instance()->CreateReceiver<message::RawMessage>(
      receiver_attrs,
      [&](const std::shared_ptr<message::RawMessage>&,
          const MessageInfo&, const config::RoleAttributes&) {
        first_count.fetch_add(1, std::memory_order_release);
      },
      config::OptionalMode::kRtps);
  auto second = Transport::Instance()->CreateReceiver<message::RawMessage>(
      second_receiver_attrs,
      [&](const std::shared_ptr<message::RawMessage>&,
          const MessageInfo&, const config::RoleAttributes&) {
        second_count.fetch_add(1, std::memory_order_release);
      },
      config::OptionalMode::kRtps);
  ASSERT_NE(first, nullptr);
  ASSERT_NE(second, nullptr);
  first->Enable();
  second->Enable();

  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          transmitter_attrs, config::OptionalMode::kRtps);
  ASSERT_NE(transmitter, nullptr);

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while ((first_count.load(std::memory_order_acquire) == 0 ||
          second_count.load(std::memory_order_acquire) == 0) &&
         std::chrono::steady_clock::now() < deadline) {
    (void)transmitter->Transmit(
        std::make_shared<message::RawMessage>("fanout"));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  EXPECT_GT(first_count.load(std::memory_order_acquire), 0);
  EXPECT_GT(second_count.load(std::memory_order_acquire), 0);
  first->Disable();
  second->Disable();
  transmitter->Disable();
}

}  // namespace
}  // namespace transport
}  // namespace cyber
