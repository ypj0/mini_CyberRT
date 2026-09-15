#include "discovery/topology_manager.h"

#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#include "gtest/gtest.h"

#include "common/global_data.h"

namespace cyber {
namespace discovery {
namespace {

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

template <typename Predicate>
bool WaitUntil(Predicate&& predicate, const std::chrono::seconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!predicate() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return predicate();
}

TEST(TopologyRemoteTest, BroadcastsWriterJoinAndLeaveAcrossProcesses) {
  const std::string channel =
      "/topology/remote-" + std::to_string(::getpid());
  const std::uint64_t channel_id =
      common::GlobalData::RegisterChannel(channel);

  int ready_pipe[2]{};
  int start_pipe[2]{};
  int event_pipe[2]{};
  ASSERT_EQ(::pipe(ready_pipe), 0);
  ASSERT_EQ(::pipe(start_pipe), 0);
  ASSERT_EQ(::pipe(event_pipe), 0);

  const pid_t child = ::fork();
  ASSERT_GE(child, 0);

  if (child == 0) {
    ::close(ready_pipe[0]);
    ::close(start_pipe[1]);
    ::close(event_pipe[0]);

    TopologyManager* topology = TopologyManager::Instance();
    auto channel_manager = topology->channel_manager();
    config::RoleAttributes writer;
    writer.host_name = "child-host";
    writer.host_ip = "127.0.0.1";
    writer.process_id = static_cast<std::int32_t>(::getpid());
    writer.channel_name = channel;
    writer.channel_id = channel_id;
    writer.id = common::GlobalData::GenerateHashId(
        channel + ":" + std::to_string(::getpid()));
    writer.node_name = "remote-node-" + std::to_string(::getpid());
    writer.message_type = "test.Message";

    const char ready = 'R';
    (void)::write(ready_pipe[1], &ready, 1);

    char command = 0;
    if (!ReadExact(start_pipe[0], &command, 1) || command != 'J') {
      _exit(2);
    }
    if (!channel_manager->Join(writer, config::ROLE_WRITER)) {
      _exit(3);
    }
    const char joined = 'J';
    (void)::write(event_pipe[1], &joined, 1);

    if (!ReadExact(start_pipe[0], &command, 1) || command != 'L') {
      _exit(4);
    }
    if (!channel_manager->Leave(writer, config::ROLE_WRITER)) {
      _exit(5);
    }
    const char left = 'L';
    (void)::write(event_pipe[1], &left, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    _exit(0);
  }

  ::close(ready_pipe[1]);
  ::close(start_pipe[0]);
  ::close(event_pipe[1]);

  char signal = 0;
  ASSERT_TRUE(ReadExact(ready_pipe[0], &signal, 1));
  ASSERT_EQ(signal, 'R');

  TopologyManager* topology = TopologyManager::Instance();
  auto channel_manager = topology->channel_manager();
  ASSERT_FALSE(channel_manager->HasWriter(channel));

  signal = 'J';
  ASSERT_EQ(::write(start_pipe[1], &signal, 1), 1);
  ASSERT_TRUE(ReadExact(event_pipe[0], &signal, 1));
  ASSERT_EQ(signal, 'J');
  ASSERT_TRUE(WaitUntil(
      [&] { return channel_manager->HasWriter(channel); },
      std::chrono::seconds(3)));

  signal = 'L';
  ASSERT_EQ(::write(start_pipe[1], &signal, 1), 1);
  ASSERT_TRUE(ReadExact(event_pipe[0], &signal, 1));
  ASSERT_EQ(signal, 'L');
  ASSERT_TRUE(WaitUntil(
      [&] { return !channel_manager->HasWriter(channel); },
      std::chrono::seconds(3)));

  int status = 0;
  ASSERT_EQ(::waitpid(child, &status, 0), child);
  EXPECT_TRUE(WIFEXITED(status));
  EXPECT_EQ(WEXITSTATUS(status), 0);

  topology->Shutdown();
  ::close(ready_pipe[0]);
  ::close(start_pipe[1]);
  ::close(event_pipe[0]);
}

}  // namespace
}  // namespace discovery
}  // namespace cyber
