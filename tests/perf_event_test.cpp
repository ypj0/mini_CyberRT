#include "event/perf_event_cache.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "common/global_data.h"
#include "event/perf_event.h"

namespace cyber {
namespace event {
namespace {

std::string TestFile(const std::string& suffix) {
  return "/tmp/cyber_perf_" + std::to_string(::getpid()) + "_" +
         suffix + ".data";
}

TEST(PerfEventTest, TransportAndSchedulerEventsHaveStableTextFormat) {
  const std::uint64_t channel_id =
      common::GlobalData::RegisterChannel("/perf/example");

  TransportEvent transport_event;
  transport_event.set_eid(
      static_cast<int>(TransPerf::DESERIALIZE));
  transport_event.set_channel_id(channel_id);
  transport_event.set_msg_seq(17);
  transport_event.set_stamp(1234);
  transport_event.set_adder("-");
  EXPECT_EQ(
      transport_event.SerializeToString(),
      "1\t5\t/perf/example\t17\t1234\t-");

  SchedEvent sched_event;
  sched_event.set_eid(2);
  sched_event.set_cr_id(42);
  sched_event.set_cr_state(3);
  sched_event.set_proc_id(1);
  sched_event.set_stamp(999);
  EXPECT_EQ(
      sched_event.SerializeToString(),
      "0\t2\t42\t3\t1\t999");

  EXPECT_EQ(
      TransportEvent::ShowTransPerf(TransPerf::TRANSMIT_BEGIN),
      "TRANSMIT_BEGIN");
  EXPECT_EQ(
      TransportEvent::ShowTransPerf(TransPerf::TRANS_END),
      "TRANS_END");
  EXPECT_EQ(
      TransportEvent::ShowTransPerf(
          static_cast<TransPerf>(100)),
      "UNKNOWN");
}

TEST(PerfEventTest, WritesQueuedEventsAndFlushesOnShutdown) {
  const std::string path = TestFile("enabled");
  (void)std::remove(path.c_str());
  PerfEventConfig config;
  config.enabled = true;
  config.file_path = path;
  config.queue_size = 32;
  config.flush_threshold = 2;

  PerfEventCache cache(config);
  ASSERT_TRUE(cache.enabled());
  EXPECT_EQ(cache.PerfFile(), path);

  const std::uint64_t channel_id =
      common::GlobalData::RegisterChannel("/perf/async");
  cache.AddTransportEvent(
      TransPerf::TRANSMIT_BEGIN, channel_id, 5, 100, "-");
  cache.AddTransportEvent(
      TransPerf::SEND, channel_id, 5, 101, "-");
  cache.AddSchedEvent(7, 88, 2, 1, 102);
  cache.Shutdown();
  EXPECT_FALSE(cache.enabled());
  EXPECT_EQ(cache.DroppedEvents(), 0U);

  std::ifstream input(path);
  ASSERT_TRUE(input.is_open());
  std::string line;
  std::string content;
  int line_count = 0;
  while (std::getline(input, line)) {
    content += line;
    content.push_back('\n');
    ++line_count;
  }
  EXPECT_EQ(line_count, 3);
  EXPECT_NE(content.find("\t/perf/async\t5\t100\t-"), std::string::npos);
  EXPECT_NE(content.find("0\t7\t88\t2\t1\t102"), std::string::npos);
  (void)std::remove(path.c_str());
}

TEST(PerfEventTest, DisabledCacheDoesNotCreateOutputFile) {
  const std::string path = TestFile("disabled");
  (void)std::remove(path.c_str());
  PerfEventConfig config;
  config.enabled = false;
  config.file_path = path;

  PerfEventCache cache(config);
  EXPECT_FALSE(cache.enabled());
  cache.AddTransportEvent(
      TransPerf::TRANSMIT_BEGIN, 1, 1);
  cache.Shutdown();

  std::ifstream input(path);
  EXPECT_FALSE(input.is_open());
}

TEST(PerfEventTest, SingletonCanBeConfiguredBeforeUse) {
  const std::string path = TestFile("singleton");
  (void)std::remove(path.c_str());
  PerfEventConfig config;
  config.enabled = true;
  config.file_path = path;
  config.queue_size = 16;
  config.flush_threshold = 1;

  ASSERT_TRUE(PerfEventCache::Configure(config));
  PerfEventCache* cache = PerfEventCache::Instance(false);
  ASSERT_NE(cache, nullptr);
  EXPECT_TRUE(cache->enabled());
  cache->AddSchedEvent(1, 2, 3, 4, 5);
  PerfEventCache::CleanUp();

  std::ifstream input(path);
  ASSERT_TRUE(input.is_open());
  std::string line;
  std::getline(input, line);
  EXPECT_EQ(line, "0\t1\t2\t3\t4\t5");
  (void)std::remove(path.c_str());
}

}  // namespace
}  // namespace event
}  // namespace cyber
