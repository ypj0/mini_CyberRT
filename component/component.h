#pragma once

#ifndef CYBER_COMPONENT_COMPONENT_H_
#define CYBER_COMPONENT_COMPONENT_H_

#include <memory>
#include <utility>
#include <vector>

#include "common/global_data.h"
#include "common/types.h"
#include "component/component_base.h"
#include "data/data_visitor.h"

namespace cyber {

/**
 * @brief 最多融合 4 路订阅消息的组件模板。
 *
 * 无消息参数的派生类只需要实现 Init；1 到 4 路消息的派生类还要实现对应
 * 参数个数的 Proc。组件内部先创建 DataVisitor 和协程处理器，再创建
 * Subscriber，保证处理器注册早于消息开始到达。
 */
template <typename M0 = NullType,
          typename M1 = NullType,
          typename M2 = NullType,
          typename M3 = NullType>
class Component : public ComponentBase {
 public:
  Component() = default;
  ~Component() override { Shutdown(); }

  bool Initialize(
      const config::ComponentConfig& config) override;

  bool Process(const std::shared_ptr<M0>& message0,
               const std::shared_ptr<M1>& message1,
               const std::shared_ptr<M2>& message2,
               const std::shared_ptr<M3>& message3);

 private:
  virtual bool Proc(const std::shared_ptr<M0>& message0,
                    const std::shared_ptr<M1>& message1,
                    const std::shared_ptr<M2>& message2,
                    const std::shared_ptr<M3>& message3) = 0;
};

template <typename M0, typename M1, typename M2, typename M3>
bool Component<M0, M1, M2, M3>::Initialize(
    const config::ComponentConfig& config) {
  if (config.readers.size() < 4U ||
      !PrepareComponent(config.name, 4U, config)) {
    return false;
  }

  try {
    std::vector<data::VisitorConfig> visitors;
    visitors.reserve(4U);
    visitors.emplace_back(
        common::GlobalData::RegisterChannel(
            config.readers[0].channel_name),
        config.readers[0].pending_queue_size);
    visitors.emplace_back(
        common::GlobalData::RegisterChannel(
            config.readers[1].channel_name),
        config.readers[1].pending_queue_size);
    visitors.emplace_back(
        common::GlobalData::RegisterChannel(
            config.readers[2].channel_name),
        config.readers[2].pending_queue_size);
    visitors.emplace_back(
        common::GlobalData::RegisterChannel(
            config.readers[3].channel_name),
        config.readers[3].pending_queue_size);

    auto visitor =
        std::make_shared<data::DataVisitor<M0, M1, M2, M3>>(
            visitors);
    const bool started = StartProcessor(
        visitor,
        [this](const std::shared_ptr<M0>& message0,
               const std::shared_ptr<M1>& message1,
               const std::shared_ptr<M2>& message2,
               const std::shared_ptr<M3>& message3) {
          return Process(message0, message1, message2, message3);
        });
    if (!started || CreateReader<M0>(config.readers[0]) == nullptr ||
        CreateReader<M1>(config.readers[1]) == nullptr ||
        CreateReader<M2>(config.readers[2]) == nullptr ||
        CreateReader<M3>(config.readers[3]) == nullptr) {
      Shutdown();
      return false;
    }
    return true;
  } catch (...) {
    Shutdown();
    return false;
  }
}

template <typename M0, typename M1, typename M2, typename M3>
bool Component<M0, M1, M2, M3>::Process(
    const std::shared_ptr<M0>& message0,
    const std::shared_ptr<M1>& message1,
    const std::shared_ptr<M2>& message2,
    const std::shared_ptr<M3>& message3) {
  if (is_shutdown()) {
    return true;
  }
  return Proc(message0, message1, message2, message3);
}

template <>
class Component<NullType, NullType, NullType, NullType>
    : public ComponentBase {
 public:
  ~Component() override { Shutdown(); }

  bool Initialize(
      const config::ComponentConfig& config) override {
    return PrepareComponent(config.name, 0U, config);
  }
};

template <typename M0>
class Component<M0, NullType, NullType, NullType>
    : public ComponentBase {
 public:
  ~Component() override { Shutdown(); }

  bool Initialize(
      const config::ComponentConfig& config) override {
    if (config.readers.size() < 1U ||
        !PrepareComponent(config.name, 1U, config)) {
      return false;
    }
    try {
      auto visitor = std::make_shared<data::DataVisitor<M0>>(
          common::GlobalData::RegisterChannel(
              config.readers[0].channel_name),
          config.readers[0].pending_queue_size);
      const bool started = StartProcessor(
          visitor,
          [this](const std::shared_ptr<M0>& message) {
            return Process(message);
          });
      if (!started ||
          CreateReader<M0>(config.readers[0]) == nullptr) {
        Shutdown();
        return false;
      }
      return true;
    } catch (...) {
      Shutdown();
      return false;
    }
  }

  bool Process(const std::shared_ptr<M0>& message) {
    if (is_shutdown()) {
      return true;
    }
    return Proc(message);
  }

 private:
  virtual bool Proc(const std::shared_ptr<M0>& message) = 0;
};

template <typename M0, typename M1>
class Component<M0, M1, NullType, NullType>
    : public ComponentBase {
 public:
  ~Component() override { Shutdown(); }

  bool Initialize(
      const config::ComponentConfig& config) override {
    if (config.readers.size() < 2U ||
        !PrepareComponent(config.name, 2U, config)) {
      return false;
    }
    try {
      std::vector<data::VisitorConfig> visitors;
      visitors.emplace_back(
          common::GlobalData::RegisterChannel(
              config.readers[0].channel_name),
          config.readers[0].pending_queue_size);
      visitors.emplace_back(
          common::GlobalData::RegisterChannel(
              config.readers[1].channel_name),
          config.readers[1].pending_queue_size);
      auto visitor =
          std::make_shared<data::DataVisitor<M0, M1>>(visitors);
      const bool started = StartProcessor(
          visitor,
          [this](const std::shared_ptr<M0>& message0,
                 const std::shared_ptr<M1>& message1) {
            return Process(message0, message1);
          });
      if (!started || CreateReader<M0>(config.readers[0]) == nullptr ||
          CreateReader<M1>(config.readers[1]) == nullptr) {
        Shutdown();
        return false;
      }
      return true;
    } catch (...) {
      Shutdown();
      return false;
    }
  }

  bool Process(const std::shared_ptr<M0>& message0,
               const std::shared_ptr<M1>& message1) {
    if (is_shutdown()) {
      return true;
    }
    return Proc(message0, message1);
  }

 private:
  virtual bool Proc(const std::shared_ptr<M0>& message0,
                    const std::shared_ptr<M1>& message1) = 0;
};

template <typename M0, typename M1, typename M2>
class Component<M0, M1, M2, NullType>
    : public ComponentBase {
 public:
  ~Component() override { Shutdown(); }

  bool Initialize(
      const config::ComponentConfig& config) override {
    if (config.readers.size() < 3U ||
        !PrepareComponent(config.name, 3U, config)) {
      return false;
    }
    try {
      std::vector<data::VisitorConfig> visitors;
      visitors.emplace_back(
          common::GlobalData::RegisterChannel(
              config.readers[0].channel_name),
          config.readers[0].pending_queue_size);
      visitors.emplace_back(
          common::GlobalData::RegisterChannel(
              config.readers[1].channel_name),
          config.readers[1].pending_queue_size);
      visitors.emplace_back(
          common::GlobalData::RegisterChannel(
              config.readers[2].channel_name),
          config.readers[2].pending_queue_size);
      auto visitor =
          std::make_shared<data::DataVisitor<M0, M1, M2>>(visitors);
      const bool started = StartProcessor(
          visitor,
          [this](const std::shared_ptr<M0>& message0,
                 const std::shared_ptr<M1>& message1,
                 const std::shared_ptr<M2>& message2) {
            return Process(message0, message1, message2);
          });
      if (!started || CreateReader<M0>(config.readers[0]) == nullptr ||
          CreateReader<M1>(config.readers[1]) == nullptr ||
          CreateReader<M2>(config.readers[2]) == nullptr) {
        Shutdown();
        return false;
      }
      return true;
    } catch (...) {
      Shutdown();
      return false;
    }
  }

  bool Process(const std::shared_ptr<M0>& message0,
               const std::shared_ptr<M1>& message1,
               const std::shared_ptr<M2>& message2) {
    if (is_shutdown()) {
      return true;
    }
    return Proc(message0, message1, message2);
  }

 private:
  virtual bool Proc(const std::shared_ptr<M0>& message0,
                    const std::shared_ptr<M1>& message1,
                    const std::shared_ptr<M2>& message2) = 0;
};

}  // namespace cyber

#endif  // CYBER_COMPONENT_COMPONENT_H_
