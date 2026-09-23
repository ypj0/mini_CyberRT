#pragma once

#ifndef CYBER_COMPONENT_COMPONENT_BASE_H_
#define CYBER_COMPONENT_COMPONENT_BASE_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <google/protobuf/text_format.h>

#include "common/environment.h"
#include "common/file.h"
#include "config/component_conf.h"
#include "node/node.h"
#include "scheduler/data_processor.h"
#include "scheduler/runtime.h"

namespace cyber {

/**
 * @brief 组件公共生命周期和资源管理。
 *
 * ComponentBase 提供 Node、配置路径、订阅者列表和后台处理任务的生命周期。
 * 派生组件只需要在 Init 中初始化资源、实现 Proc 业务逻辑，框架负责把
 * DataVisitor 的等待循环封装为 C++20 协程。
 */
class ComponentBase
    : public std::enable_shared_from_this<ComponentBase> {
 public:
  template <typename MessageT>
  using Subscriber = cyber::Subscriber<MessageT>;

  ComponentBase() = default;
  virtual ~ComponentBase() { Shutdown(); }

  ComponentBase(const ComponentBase&) = delete;
  ComponentBase& operator=(const ComponentBase&) = delete;

  virtual bool Initialize(
      const config::ComponentConfig&) {
    return false;
  }
  virtual bool Initialize(
      const config::TimerComponentConfig&) {
    return false;
  }

  virtual void Shutdown() {
    if (is_shutdown_.exchange(true, std::memory_order_acq_rel)) {
      return;
    }

    StopProcessingTasks();
    Clear();
    for (const auto& subscriber : subscribers_) {
      if (subscriber != nullptr) {
        subscriber->Shutdown();
      }
    }
    subscribers_.clear();
    node_.reset();
  }

  /**
   * @brief 读取组件实现自己的 Protobuf 配置。
   *
   * 依次尝试二进制 Protobuf 和 protobuf TextFormat，兼容 CMW/CyberRT 常见
   * 的 `.conf` 写法。配置文件路径来自 ComponentConfig::config_file_path。
   */
  template <typename ProtoConfig>
  bool GetProtoConfig(ProtoConfig* config) const {
    if (config == nullptr || config_file_path_.empty()) {
      return false;
    }
    std::ifstream input(config_file_path_, std::ios::binary);
    if (!input.is_open()) {
      return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string content = buffer.str();

    if (config->ParseFromString(content)) {
      return true;
    }
    return google::protobuf::TextFormat::ParseFromString(
        content, config);
  }

 protected:
  virtual bool Init() = 0;
  virtual void Clear() {}

  const std::string& ConfigFilePath() const noexcept {
    return config_file_path_;
  }
  const std::string& FlagFilePath() const noexcept {
    return flag_file_path_;
  }
  const std::shared_ptr<Node>& node() const noexcept { return node_; }
  bool is_shutdown() const noexcept {
    return is_shutdown_.load(std::memory_order_acquire);
  }

  void LoadConfigFiles(const config::ComponentConfig& config) {
    LoadConfigPaths(config.config_file_path, config.flag_file_path);
  }

  void LoadConfigFiles(
      const config::TimerComponentConfig& config) {
    LoadConfigPaths(config.config_file_path, config.flag_file_path);
  }

  bool PrepareComponent(const std::string& node_name,
                        const std::size_t required_readers,
                        const config::ComponentConfig& config) {
    if (is_shutdown_.load(std::memory_order_acquire) ||
        node_ != nullptr || node_name.empty() ||
        config.readers.size() < required_readers) {
      return false;
    }

    std::unique_ptr<Node> node = CreateNode(node_name);
    if (node == nullptr) {
      return false;
    }
    node_ = std::shared_ptr<Node>(std::move(node));
    LoadConfigFiles(config);
    if (!Init()) {
      node_.reset();
      return false;
    }
    return true;
  }

  bool PrepareComponent(
      const std::string& node_name,
      const config::TimerComponentConfig& config) {
    if (is_shutdown_.load(std::memory_order_acquire) ||
        node_ != nullptr || node_name.empty()) {
      return false;
    }

    std::unique_ptr<Node> node = CreateNode(node_name);
    if (node == nullptr) {
      return false;
    }
    node_ = std::shared_ptr<Node>(std::move(node));
    LoadConfigFiles(config);
    if (!Init()) {
      node_.reset();
      return false;
    }
    return true;
  }

  template <typename MessageT>
  std::shared_ptr<Subscriber<MessageT>> CreateReader(
      const config::ReaderConfig& reader_config) {
    if (node_ == nullptr || reader_config.channel_name.empty()) {
      return nullptr;
    }

    SubscriberConfig subscriber_config;
    subscriber_config.channel_name = reader_config.channel_name;
    subscriber_config.qos_profile = reader_config.qos_profile;
    subscriber_config.pending_queue_size =
        reader_config.pending_queue_size;
    auto subscriber =
        node_->CreateSubscriber<MessageT>(subscriber_config);
    if (subscriber == nullptr) {
      return nullptr;
    }
    subscribers_.emplace_back(subscriber);
    return subscriber;
  }

  template <typename Visitor, typename Callback>
  bool StartProcessor(std::shared_ptr<Visitor> visitor,
                      Callback callback) {
    if (node_ == nullptr || visitor == nullptr) {
      return false;
    }

    static std::atomic<std::uint64_t> sequence{1};
    const std::string task_name =
        node_->Name() + "_component_" +
        std::to_string(
            sequence.fetch_add(1, std::memory_order_relaxed));
    scheduler::TaskHandle task =
        scheduler::CoroutineRuntime::Instance()
            ->scheduler()
            .CreateTask(
                task_name,
                [visitor = std::move(visitor),
                 callback = std::move(callback)](
                    std::shared_ptr<coroutine::TaskContext> context) mutable {
                  return scheduler::RunDataProcessor(
                      visitor, std::move(context),
                      std::move(callback));
                });
    if (!task.Valid()) {
      return false;
    }
    processing_tasks_.emplace_back(task);
    return true;
  }

 private:
  void LoadConfigPaths(const std::string& config_path,
                       const std::string& flag_path) {
    if (!config_path.empty()) {
      config_file_path_ =
          config_path.front() == '/'
              ? config_path
              : common::GetAbsolutePath(
                    common::WorkRoot(), config_path);
    }
    if (!flag_path.empty()) {
      flag_file_path_ =
          flag_path.front() == '/'
              ? flag_path
              : common::GetAbsolutePath(
                    common::WorkRoot(), flag_path);
    }
  }

  void StopProcessingTasks() {
    for (auto& task : processing_tasks_) {
      if (!task.Valid()) {
        continue;
      }
      task.RequestStop();
      if (!task.WaitFor(std::chrono::seconds(3))) {
        task.Cancel();
        (void)task.WaitFor(std::chrono::seconds(1));
      }
    }
    processing_tasks_.clear();
  }

  std::atomic<bool> is_shutdown_{false};
  std::shared_ptr<Node> node_;
  std::string config_file_path_;
  std::string flag_file_path_;
  std::vector<std::shared_ptr<SubscriberBase>> subscribers_;
  std::vector<scheduler::TaskHandle> processing_tasks_;
};

}  // namespace cyber

#endif  // CYBER_COMPONENT_COMPONENT_BASE_H_
