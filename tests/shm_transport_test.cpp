#include "transport/transport.h"

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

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

TEST(ShmTransportTest, DeliversAllMessagesRetainedInRing) {
  const std::string channel =
      "/shm/ring-" + std::to_string(::getpid());
  const auto attrs = MakeShmAttributes(channel);
  constexpr std::size_t kMessageCount = 5;

  std::mutex mutex;
  std::condition_variable ready;
  std::vector<std::string> received;
  auto receiver =
      Transport::Instance()->CreateReceiver<message::RawMessage>(
          attrs,
          [&](const std::shared_ptr<message::RawMessage>& message,
              const MessageInfo&, const config::RoleAttributes&) {
            std::lock_guard<std::mutex> lock(mutex);
            received.emplace_back(message->message);
            ready.notify_all();
          },
          config::OptionalMode::kShm);
  ASSERT_NE(receiver, nullptr);
  receiver->Enable();

  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          attrs, config::OptionalMode::kShm);
  ASSERT_NE(transmitter, nullptr);
  for (std::size_t index = 0; index < kMessageCount; ++index) {
    ASSERT_TRUE(transmitter->Transmit(
        std::make_shared<message::RawMessage>(
            "message-" + std::to_string(index))));
  }

  {
    std::unique_lock<std::mutex> lock(mutex);
    ASSERT_TRUE(ready.wait_for(
        lock, std::chrono::seconds(2),
        [&] { return received.size() == kMessageCount; }));
  }

  EXPECT_EQ(
      received,
      (std::vector<std::string>{
          "message-0", "message-1", "message-2",
          "message-3", "message-4"}));

  receiver->Disable();
  transmitter->Disable();
  shm::RemoveSegment<message::RawMessage>(attrs.channel_id);
}

TEST(ShmTransportTest, PreservesSenderSequenceAndTimestampMetadata) {
  const std::string channel =
      "/shm/metadata-" + std::to_string(::getpid());
  const auto attrs = MakeShmAttributes(channel);
  std::mutex mutex;
  std::condition_variable ready;
  bool received = false;
  MessageInfo received_info;

  auto receiver =
      Transport::Instance()->CreateReceiver<message::RawMessage>(
          attrs,
          [&](const std::shared_ptr<message::RawMessage>&,
              const MessageInfo& info,
              const config::RoleAttributes&) {
            std::lock_guard<std::mutex> lock(mutex);
            received_info = info;
            received = true;
            ready.notify_all();
          },
          config::OptionalMode::kShm);
  ASSERT_NE(receiver, nullptr);
  receiver->Enable();

  auto transmitter =
      Transport::Instance()->CreateTransmitter<message::RawMessage>(
          attrs, config::OptionalMode::kShm);
  ASSERT_NE(transmitter, nullptr);
  MessageInfo info;
  info.set_seq_num(static_cast<std::uint64_t>(77));
  info.set_timestamp_ns(static_cast<std::uint64_t>(987654321));
  ASSERT_TRUE(transmitter->Transmit(
      std::make_shared<message::RawMessage>("metadata"), info));

  {
    std::unique_lock<std::mutex> lock(mutex);
    ASSERT_TRUE(ready.wait_for(
        lock, std::chrono::seconds(2), [&] { return received; }));
  }
  // 与 CMW 一致，发送端的传输身份由当前 Transmitter 决定，不能由消息参数
  // 冒充成其他发送者。
  EXPECT_EQ(received_info.sender_id(),
            transmitter->id().HashValue());
  EXPECT_EQ(received_info.seq_num(), 77U);
  EXPECT_EQ(received_info.timestamp_ns(), 987654321U);

  receiver->Disable();
  transmitter->Disable();
  shm::RemoveSegment<message::RawMessage>(attrs.channel_id);
}

TEST(ShmTransportTest, SlowReaderReportsOldestRetainedSequence) {
  const std::string channel =
      "/shm/slow-reader-" + std::to_string(::getpid());
  const auto attrs = MakeShmAttributes(channel);
  const std::string name =
      shm::SegmentName<message::RawMessage>(attrs.channel_id);

  shm::ShmSegment writer;
  shm::ShmSegment reader;
  ASSERT_TRUE(writer.Open(name));
  ASSERT_TRUE(reader.Open(name));

  for (std::size_t index = 0;
       index < shm::kRingSlotCount + 2U; ++index) {
    const char value = static_cast<char>(index);
    ASSERT_TRUE(writer.Publish(
        &value, sizeof(value), 1, index + 1U, 100 + index));
  }

  std::vector<char> payload;
  shm::ReadMetadata metadata;
  std::uint64_t oldest = 0;
  EXPECT_EQ(reader.Read(1, &payload, &metadata, &oldest),
            shm::ReadStatus::kOverwritten);
  EXPECT_EQ(oldest, 3U);

  const std::uint64_t latest = writer.LatestSequence();
  ASSERT_EQ(latest, shm::kRingSlotCount + 2U);
  ASSERT_EQ(reader.Read(latest, &payload, &metadata, &oldest),
            shm::ReadStatus::kOk);
  ASSERT_EQ(payload.size(), 1U);
  EXPECT_EQ(
      static_cast<unsigned char>(payload[0]),
      static_cast<unsigned char>(shm::kRingSlotCount + 1U));
  EXPECT_EQ(metadata.sequence, latest);

  reader.Reset();
  writer.Reset();
  shm::RemoveSegment<message::RawMessage>(attrs.channel_id);
}

}  // namespace
}  // namespace transport
}  // namespace cyber
