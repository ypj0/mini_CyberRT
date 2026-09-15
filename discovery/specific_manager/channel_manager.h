#pragma once

#ifndef CYBER_DISCOVERY_CHANNEL_MANAGER_H_
#define CYBER_DISCOVERY_CHANNEL_MANAGER_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common/global_data.h"
#include "discovery/manager.h"

namespace cyber {
namespace discovery {

/**
 * @brief 按 Channel 维护 Writer/Reader 的本地拓扑表。
 *
 * 一个 Channel 可以对应多个 Writer 和多个 Reader。Join/Leave 使用端点
 * RoleAttributes::id 区分具体端点，因此同一 Node 下同 Channel 的两个端点
 * 不会互相覆盖。
 */
class ChannelManager final : public Manager {
 public:
  using RoleAttrVec = std::vector<config::RoleAttributes>;

  explicit ChannelManager(std::shared_ptr<ChangeBus> bus = nullptr)
      : Manager(std::move(bus)) {}

  bool Join(const config::RoleAttributes& input,
            const config::RoleType role) {
    if (role != config::ROLE_WRITER &&
        role != config::ROLE_READER) {
      return false;
    }
    if (input.channel_name.empty() || input.id == 0) {
      return false;
    }

    config::RoleAttributes attr = input;
    if (attr.channel_id == 0) {
      attr.channel_id =
          common::GlobalData::RegisterChannel(attr.channel_name);
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      ChannelEntry& entry = channels_[attr.channel_id];
      entry.channel_name = attr.channel_name;
      auto& roles =
          role == config::ROLE_WRITER ? entry.writers : entry.readers;
      if (!roles.emplace(attr.id, attr).second) {
        return false;
      }
    }
    Broadcast(attr, role, config::OPT_JOIN);
    return true;
  }

  bool Leave(const config::RoleAttributes& input,
             const config::RoleType role) {
    if (role != config::ROLE_WRITER &&
        role != config::ROLE_READER) {
      return false;
    }
    if (input.channel_id == 0 || input.id == 0) {
      return false;
    }

    {
      std::lock_guard<std::mutex> lock(mutex_);
      auto channel = channels_.find(input.channel_id);
      if (channel == channels_.end()) {
        return false;
      }
      auto& roles = role == config::ROLE_WRITER
                        ? channel->second.writers
                        : channel->second.readers;
      auto existing = roles.find(input.id);
      if (existing == roles.end()) {
        return false;
      }
      roles.erase(existing);
    }
    Broadcast(input, role, config::OPT_LEAVE);
    return true;
  }

  void GetWritersOfChannel(
      const std::string& channel_name, RoleAttrVec* writers) const {
    Collect(channel_name, true, writers, false);
  }

  void GetReadersOfChannel(
      const std::string& channel_name, RoleAttrVec* readers) const {
    Collect(channel_name, false, readers, false);
  }

  void GetWritersOfNode(const std::string& node_name,
                        RoleAttrVec* writers) const {
    Collect(node_name, true, writers, true);
  }

  void GetReadersOfNode(const std::string& node_name,
                        RoleAttrVec* readers) const {
    Collect(node_name, false, readers, true);
  }

  void GetWriters(RoleAttrVec* writers) const {
    CollectAll(writers, true);
  }

  void GetReaders(RoleAttrVec* readers) const {
    CollectAll(readers, false);
  }

  void GetChannelNames(std::vector<std::string>* channels) const {
    if (channels == nullptr) {
      return;
    }
    channels->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    channels->reserve(channels_.size());
    for (const auto& [id, entry] : channels_) {
      (void)id;
      channels->emplace_back(entry.channel_name);
    }
  }

  void GetMsgType(const std::string& channel_name,
                  std::string* message_type) const {
    if (message_type == nullptr) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, entry] : channels_) {
      (void)id;
      if (entry.channel_name != channel_name) {
        continue;
      }
      if (!entry.writers.empty()) {
        *message_type = entry.writers.begin()->second.message_type;
      } else if (!entry.readers.empty()) {
        *message_type = entry.readers.begin()->second.message_type;
      } else {
        message_type->clear();
      }
      return;
    }
    message_type->clear();
  }

  bool HasWriter(const std::string& channel_name) const {
    return HasRole(channel_name, true);
  }
  bool HasReader(const std::string& channel_name) const {
    return HasRole(channel_name, false);
  }
  bool HasChannel(const std::string& channel_name) const {
    return HasWriter(channel_name) || HasReader(channel_name);
  }

  bool IsMessageTypeMatching(const std::string& lhs,
                             const std::string& rhs) const {
    return lhs.empty() || rhs.empty() || lhs == rhs;
  }

  void GetUpstreamOfNode(const std::string& node_name,
                         RoleAttrVec* upstream) const {
    if (upstream == nullptr) {
      return;
    }
    upstream->clear();
    std::lock_guard<std::mutex> lock(mutex_);

    for (const auto& [id, entry] : channels_) {
      (void)id;
      bool node_is_reader = false;
      for (const auto& [endpoint, reader] : entry.readers) {
        (void)endpoint;
        if (reader.node_name == node_name) {
          node_is_reader = true;
          break;
        }
      }
      if (!node_is_reader) {
        continue;
      }
      for (const auto& [endpoint, writer] : entry.writers) {
        (void)endpoint;
        AppendUnique(upstream, writer);
      }
    }
  }

  void GetDownstreamOfNode(const std::string& node_name,
                           RoleAttrVec* downstream) const {
    if (downstream == nullptr) {
      return;
    }
    downstream->clear();
    std::lock_guard<std::mutex> lock(mutex_);

    for (const auto& [id, entry] : channels_) {
      (void)id;
      bool node_is_writer = false;
      for (const auto& [endpoint, writer] : entry.writers) {
        (void)endpoint;
        if (writer.node_name == node_name) {
          node_is_writer = true;
          break;
        }
      }
      if (!node_is_writer) {
        continue;
      }
      for (const auto& [endpoint, reader] : entry.readers) {
        (void)endpoint;
        AppendUnique(downstream, reader);
      }
    }
  }

  void Reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    channels_.clear();
  }

  /**
   * @brief 应用来自其他进程 Writer/Reader 的 Join/Leave。
   */
  bool ApplyRemote(const config::RoleAttributes& attr,
                   const config::RoleType role,
                   const config::OperateType operation) {
    if (role != config::ROLE_WRITER &&
        role != config::ROLE_READER) {
      return false;
    }
    if (attr.channel_id == 0 || attr.id == 0) {
      return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (operation == config::OPT_JOIN) {
      ChannelEntry& entry = channels_[attr.channel_id];
      entry.channel_name = attr.channel_name;
      auto& roles =
          role == config::ROLE_WRITER ? entry.writers : entry.readers;
      return roles.emplace(attr.id, attr).second;
    }
    if (operation == config::OPT_LEAVE) {
      auto channel = channels_.find(attr.channel_id);
      if (channel == channels_.end()) {
        return false;
      }
      auto& roles = role == config::ROLE_WRITER
                        ? channel->second.writers
                        : channel->second.readers;
      return roles.erase(attr.id) != 0;
    }
    return false;
  }

 private:
  struct ChannelEntry {
    std::string channel_name;
    std::unordered_map<std::uint64_t, config::RoleAttributes> writers;
    std::unordered_map<std::uint64_t, config::RoleAttributes> readers;
  };

  static void AppendUnique(RoleAttrVec* output,
                           const config::RoleAttributes& attr) {
    for (const auto& existing : *output) {
      if (existing.id == attr.id) {
        return;
      }
    }
    output->emplace_back(attr);
  }

  bool HasRole(const std::string& channel_name,
               const bool writer) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, entry] : channels_) {
      (void)id;
      if (entry.channel_name != channel_name) {
        continue;
      }
      return !(writer ? entry.writers : entry.readers).empty();
    }
    return false;
  }

  void Collect(const std::string& key, const bool writer,
               RoleAttrVec* output, const bool by_node) const {
    if (output == nullptr) {
      return;
    }
    output->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, entry] : channels_) {
      (void)id;
      if (!by_node && entry.channel_name != key) {
        continue;
      }
      const auto& roles = writer ? entry.writers : entry.readers;
      for (const auto& [endpoint, attr] : roles) {
        (void)endpoint;
        if (!by_node || attr.node_name == key) {
          output->emplace_back(attr);
        }
      }
    }
  }

  void CollectAll(RoleAttrVec* output, const bool writer) const {
    if (output == nullptr) {
      return;
    }
    output->clear();
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, entry] : channels_) {
      (void)id;
      const auto& roles = writer ? entry.writers : entry.readers;
      for (const auto& [endpoint, attr] : roles) {
        (void)endpoint;
        output->emplace_back(attr);
      }
    }
  }

  mutable std::mutex mutex_;
  std::unordered_map<std::uint64_t, ChannelEntry> channels_;
};

}  // namespace discovery
}  // namespace cyber

#endif  // CYBER_DISCOVERY_CHANNEL_MANAGER_H_
