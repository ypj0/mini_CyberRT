#include "transport/transport.h"

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "message/raw_message.h"
#include "transport/shm/shm_segment.h"

namespace cyber {
namespace transport {
namespace {

config::RoleAttributes MakeShmAttributes(const std::string& channel) {
  config::RoleAttributes attributes;
  attributes.channel_name = channel;
  attributes.channel_id =
      common::GlobalData::RegisterChannel(channel);
  attributes.node_name = "shm-test";
  attributes.node_id =
      common::GlobalData::RegisterNode(attributes.node_name);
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

TEST(ShmTransportTest, DeliversRawMessageAcrossProcesses) {
  const std::string channel =
      "/shm/cross-process-" + std::to_string(::getpid());
  const auto attrs = MakeShmAttributes(channel);
  int ready_pipe[2]{};
  int result_pipe[2]{};
  ASSERT_EQ(::pipe(ready_pipe), 0);
  ASSERT_EQ(::pipe(result_pipe), 0);

  const pid_t child = ::fork();
  ASSERT_GE(child, 0);

  if (child == 0) {
    ::close(ready_pipe[0]);
    ::close(result_pipe[0]);

    std::atomic<bool> received{false};
    auto receiver =
        Transport::Instance()->CreateReceiver<message::RawMessage>(
            attrs,
            [&](const std::shared_ptr<message::RawMessage>& message,
                const MessageInfo&, const config::RoleAttributes&) {
              const std::uint32_t size =
                  static_cast<std::uint32_t>(message->message.size());
              (void)::write(result_pipe[1], &size, sizeof(size));
              (void)::write(result_pipe[1], message->message.data(), size);
              received.store(true, std::memory_order_release);
            },
            config::OptionalMode::kShm);
    if (receiver == nullptr) {
      _exit(2);
    }
    receiver->Enable();
    const char ready = 'R';
    (void)::write(ready_pipe[1], &ready, 1);

    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!received.load(std::memory_order_acquire) &&
           std::chrono::steady_clock::now() < deadline) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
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
          attrs, config::OptionalMode::kShm);
  ASSERT_NE(transmitter, nullptr);
  ASSERT_TRUE(transmitter->Transmit(
      std::make_shared<message::RawMessage>("cross-process")));

  std::uint32_t size = 0;
  ASSERT_TRUE(ReadExact(result_pipe[0], &size, sizeof(size)));
  std::string received(size, '\0');
  ASSERT_TRUE(ReadExact(result_pipe[0], received.data(), size));
  EXPECT_EQ(received, "cross-process");

  int status = 0;
  ASSERT_EQ(::waitpid(child, &status, 0), child);
  EXPECT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 0);

  transmitter->Disable();
  ::close(ready_pipe[0]);
  ::close(result_pipe[0]);
  shm::RemoveSegment<message::RawMessage>(attrs.channel_id);
}

TEST(ShmTransportTest, RejectsOversizedMessages) {
  const std::string channel =
      "/shm/oversized-" + std::to_string(::getpid());
  const auto attrs = MakeShmAttributes(channel);
  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          attrs, config::OptionalMode::kShm);
  ASSERT_NE(transmitter, nullptr);

  auto oversized = std::make_shared<message::RawMessage>(
      std::string(shm::kMaxMessageBytes, 'x'));
  EXPECT_FALSE(transmitter->Transmit(oversized));

  transmitter->Disable();
  shm::RemoveSegment<message::RawMessage>(attrs.channel_id);
}

}  // namespace
}  // namespace transport
}  // namespace cyber
