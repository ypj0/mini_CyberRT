#include "component/component.h"

#include <gtest/gtest.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "component/timer_component.h"
#include "message/raw_message.h"
#include "tests/protos/unit_test.pb.h"

namespace cyber {
namespace {

using namespace std::chrono_literals;

std::string Unique(const std::string& prefix) {
  static std::atomic<std::uint64_t> sequence{1};
  return prefix + "_" + std::to_string(::getpid()) + "_" +
         std::to_string(sequence.fetch_add(1));
}

class MessageComponent final : public Component<message::RawMessage> {
 public:
  bool received() const {
    return received_.load(std::memory_order_acquire);
  }

  std::string payload() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return payload_;
  }

  bool WaitForMessage() {
    std::unique_lock<std::mutex> lock(mutex_);
    return ready_.wait_for(
        lock, std::chrono::seconds(3),
        [this] { return received(); });
  }

 private:
  bool Init() override { return true; }

  bool Proc(
      const std::shared_ptr<message::RawMessage>& message) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      payload_ = message->message;
      received_.store(true, std::memory_order_release);
    }
    ready_.notify_all();
    return true;
  }

  std::atomic<bool> received_{false};
  mutable std::mutex mutex_;
  std::condition_variable ready_;
  std::string payload_;
};

TEST(ComponentTest, ReceivesMessageThroughDataVisitorCoroutine) {
  const std::string channel = Unique("/component/channel");
  const std::string config_path =
      "/tmp/" + Unique("component_proto") + ".conf";
  {
    std::ofstream output(config_path, std::ios::trunc);
    ASSERT_TRUE(output.is_open());
    output << "class_name: \"UnitTest\"\ncase_name: \"component\"\n";
  }

  config::ComponentConfig config;
  config.name = Unique("component");
  config.config_file_path = config_path;
  config::ReaderConfig reader;
  reader.channel_name = channel;
  config.readers.emplace_back(reader);

  auto component = std::make_shared<MessageComponent>();
  ASSERT_TRUE(component->Initialize(config));

  message::proto::UnitTest proto_config;
  ASSERT_TRUE(component->GetProtoConfig(&proto_config));
  EXPECT_EQ(proto_config.class_name(), "UnitTest");
  EXPECT_EQ(proto_config.case_name(), "component");

  auto node = CreateNode(Unique("component_publisher"));
  ASSERT_NE(node, nullptr);
  auto publisher =
      node->CreatePublisher<message::RawMessage>(channel);
  ASSERT_NE(publisher, nullptr);

  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (!component->received() &&
         std::chrono::steady_clock::now() < deadline) {
    (void)publisher->Publish(
        std::make_shared<message::RawMessage>("component-data"));
    std::this_thread::sleep_for(20ms);
  }
  ASSERT_TRUE(component->WaitForMessage());
  EXPECT_EQ(component->payload(), "component-data");

  component->Shutdown();
  publisher->Shutdown();
  (void)std::remove(config_path.c_str());
}

class PeriodicComponent final : public TimerComponent {
 public:
  bool Init() override { return true; }

  bool WaitForCount(const int expected) {
    std::unique_lock<std::mutex> lock(mutex_);
    return ready_.wait_for(
        lock, std::chrono::seconds(2),
        [this, expected] { return count_ >= expected; });
  }

 private:
  bool Proc() override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      ++count_;
    }
    ready_.notify_all();
    return true;
  }

  std::mutex mutex_;
  std::condition_variable ready_;
  int count_ = 0;
};

class TwoMessageComponent final
    : public Component<message::RawMessage, message::RawMessage> {
 public:
  bool received() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return count_ > 0;
  }

  bool WaitForFusion(int* primary_count) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!ready_.wait_for(
            lock, std::chrono::seconds(3),
            [this] { return count_ > 0; })) {
      return false;
    }
    *primary_count = count_;
    return true;
  }

  std::string primary() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return primary_;
  }

  std::string secondary() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return secondary_;
  }

 private:
  bool Init() override { return true; }

  bool Proc(
      const std::shared_ptr<message::RawMessage>& primary,
      const std::shared_ptr<message::RawMessage>& secondary) override {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      primary_ = primary->message;
      secondary_ = secondary->message;
      ++count_;
    }
    ready_.notify_all();
    return true;
  }

  mutable std::mutex mutex_;
  std::condition_variable ready_;
  int count_ = 0;
  std::string primary_;
  std::string secondary_;
};

class ThreeMessageComponent final
    : public Component<
          message::RawMessage, message::RawMessage,
          message::RawMessage> {
 private:
  bool Init() override { return true; }
  bool Proc(
      const std::shared_ptr<message::RawMessage>&,
      const std::shared_ptr<message::RawMessage>&,
      const std::shared_ptr<message::RawMessage>&) override {
    return true;
  }
};

class FourMessageComponent final
    : public Component<
          message::RawMessage, message::RawMessage,
          message::RawMessage, message::RawMessage> {
 private:
  bool Init() override { return true; }
  bool Proc(
      const std::shared_ptr<message::RawMessage>&,
      const std::shared_ptr<message::RawMessage>&,
      const std::shared_ptr<message::RawMessage>&,
      const std::shared_ptr<message::RawMessage>&) override {
    return true;
  }
};

TEST(ComponentTest, TimerComponentInvokesProcByInterval) {
  config::TimerComponentConfig config;
  config.name = Unique("timer_component");
  config.interval = 15;

  auto component = std::make_shared<PeriodicComponent>();
  ASSERT_TRUE(component->Initialize(config));
  EXPECT_EQ(component->GetInterval(), 15U);
  EXPECT_TRUE(component->WaitForCount(2));

  component->Shutdown();
  component->Shutdown();
}

TEST(ComponentTest, FusesTwoChannelsUsingPrimaryAsTrigger) {
  config::ComponentConfig config;
  config.name = Unique("component_two");
  const std::string primary_channel = Unique("/component/two_primary");
  const std::string secondary_channel = Unique("/component/two_secondary");
  config::ReaderConfig primary_reader;
  primary_reader.channel_name = primary_channel;
  config::ReaderConfig secondary_reader;
  secondary_reader.channel_name = secondary_channel;
  config.readers = {primary_reader, secondary_reader};

  auto component = std::make_shared<TwoMessageComponent>();
  ASSERT_TRUE(component->Initialize(config));

  auto node = CreateNode(Unique("component_two_publisher"));
  ASSERT_NE(node, nullptr);
  auto primary_publisher =
      node->CreatePublisher<message::RawMessage>(primary_channel);
  auto secondary_publisher =
      node->CreatePublisher<message::RawMessage>(secondary_channel);
  ASSERT_NE(primary_publisher, nullptr);
  ASSERT_NE(secondary_publisher, nullptr);

  int count = 0;
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (!component->received() &&
         std::chrono::steady_clock::now() < deadline) {
    (void)secondary_publisher->Publish(
        std::make_shared<message::RawMessage>("secondary"));
    (void)primary_publisher->Publish(
        std::make_shared<message::RawMessage>("primary"));
    std::this_thread::sleep_for(20ms);
  }
  ASSERT_TRUE(component->WaitForFusion(&count));
  EXPECT_GT(count, 0);
  EXPECT_EQ(component->primary(), "primary");
  EXPECT_EQ(component->secondary(), "secondary");

  component->Shutdown();
  primary_publisher->Shutdown();
  secondary_publisher->Shutdown();
}

TEST(ComponentTest, InstantiatesThreeAndFourChannelTemplates) {
  auto make_config = [](const std::string& name,
                        const int readers) {
    config::ComponentConfig config;
    config.name = name;
    for (int index = 0; index < readers; ++index) {
      config::ReaderConfig reader;
      reader.channel_name =
          Unique("/component/multi_" + std::to_string(index));
      config.readers.emplace_back(reader);
    }
    return config;
  };

  auto three = std::make_shared<ThreeMessageComponent>();
  EXPECT_TRUE(three->Initialize(
      make_config(Unique("component_three"), 3)));
  three->Shutdown();

  auto four = std::make_shared<FourMessageComponent>();
  EXPECT_TRUE(four->Initialize(
      make_config(Unique("component_four"), 4)));
  four->Shutdown();
}

}  // namespace
}  // namespace cyber
