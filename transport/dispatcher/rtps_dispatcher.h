#pragma once

#ifndef CYBER_TRANSPORT_DISPATCHER_RTPS_DISPATCHER_H_
#define CYBER_TRANSPORT_DISPATCHER_RTPS_DISPATCHER_H_

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <fastrtps/rtps/RTPSDomain.h>
#include <fastrtps/rtps/history/ReaderHistory.h>
#include <fastrtps/rtps/reader/RTPSReader.h>

#include "config/role_attributes.h"
#include "message/message_traits.h"
#include "transport/message/message_info.h"
#include "transport/receiver/receiver.h"
#include "transport/rtps/attributes_filler.h"
#include "transport/rtps/participant.h"
#include "transport/rtps/reader_listener.h"

namespace cyber {
namespace transport {

/**
 * @brief 进程级 RTPS Reader 与订阅回调分发器。
 *
 * 相同 Channel 和消息类型只创建一份 RTPS Reader，之后把解析后的消息广播给
 * 该 Channel 上所有 Receiver。Reader 的回调线程只负责把字节解析成 MessageT；
 * 与 SHM/进程内后端保持同一 Receiver 语义。
 */
class RtpsDispatcher {
 public:
  using RawCallback = std::function<void(
      const std::shared_ptr<std::string>&, const MessageInfo&)>;

  static RtpsDispatcher* Instance(bool create_if_needed = true) {
    static std::atomic<RtpsDispatcher*> instance{nullptr};
    static std::once_flag once;
    if (!create_if_needed) {
      return instance.load(std::memory_order_acquire);
    }
    std::call_once(once, [] {
      instance.store(new (std::nothrow) RtpsDispatcher(),
                     std::memory_order_release);
    });
    return instance.load(std::memory_order_acquire);
  }

  ~RtpsDispatcher();

  void set_participant(rtps::ParticipantPtr participant) {
    std::lock_guard<std::mutex> lock(participant_mutex_);
    participant_ = std::move(participant);
  }

  template <typename MessageT>
  void AddListener(
      const config::RoleAttributes& self_attr,
      const typename Receiver<MessageT>::MessageListener& listener) {
    if (!listener) {
      return;
    }

    const std::string type_name = message::MessageType<MessageT>();
    const std::string key = ReaderKey(self_attr.channel_id, type_name);
    RawCallback adapter =
        [listener, self_attr](
            const std::shared_ptr<std::string>& bytes,
            const MessageInfo& message_info) {
          auto message = std::make_shared<MessageT>();
          if (!message::ParseFromHC(
                  bytes->data(), static_cast<int>(bytes->size()),
                  message.get())) {
            return;
          }
          listener(message, message_info, self_attr);
        };

    {
      std::lock_guard<std::mutex> lock(listeners_mutex_);
      listeners_[key][self_attr.id] = std::move(adapter);
    }
    EnsureReader<MessageT>(self_attr, type_name, key);
  }

  template <typename MessageT>
  void RemoveListener(const config::RoleAttributes& self_attr) {
    const std::string key = ReaderKey(
        self_attr.channel_id, message::MessageType<MessageT>());
    std::lock_guard<std::mutex> lock(listeners_mutex_);
    auto it = listeners_.find(key);
    if (it == listeners_.end()) {
      return;
    }
    it->second.erase(self_attr.id);
    if (it->second.empty()) {
      listeners_.erase(it);
    }
  }

  void Shutdown();

 private:
  struct ReaderEntry {
    std::unique_ptr<eprosima::fastrtps::rtps::ReaderHistory> history;
    eprosima::fastrtps::rtps::RTPSReader* reader = nullptr;
    std::shared_ptr<rtps::RtpsReaderListener> listener;
  };

  RtpsDispatcher() = default;
  RtpsDispatcher(const RtpsDispatcher&) = delete;
  RtpsDispatcher& operator=(const RtpsDispatcher&) = delete;

  static std::string ReaderKey(const std::uint64_t channel_id,
                               const std::string& type_name) {
    return std::to_string(channel_id) + ":" + type_name;
  }

  template <typename MessageT>
  void EnsureReader(const config::RoleAttributes& self_attr,
                    const std::string& type_name,
                    const std::string& key) {
    std::lock_guard<std::mutex> readers_lock(readers_mutex_);
    if (readers_.find(key) != readers_.end()) {
      return;
    }

    rtps::ParticipantPtr participant;
    {
      std::lock_guard<std::mutex> participant_lock(participant_mutex_);
      participant = participant_;
    }
    if (participant == nullptr || participant->Get() == nullptr) {
      return;
    }

    auto attributes = rtps::FillReaderAttributes(
        self_attr.channel_name, type_name, self_attr.qos_profile);
    auto listener = std::make_shared<rtps::RtpsReaderListener>(
        [this, key](const std::shared_ptr<std::string>& bytes,
                    const MessageInfo& info) {
          OnMessage(key, bytes, info);
        });
    auto history =
        std::make_unique<eprosima::fastrtps::rtps::ReaderHistory>(
            attributes.history);

    eprosima::fastrtps::rtps::RTPSReader* reader =
        eprosima::fastrtps::rtps::RTPSDomain::createRTPSReader(
            participant->Get(), attributes.reader, history.get(),
            listener.get());
    if (reader == nullptr) {
      return;
    }

    if (!participant->Get()->registerReader(
            reader, attributes.topic, attributes.qos)) {
      eprosima::fastrtps::rtps::RTPSDomain::removeRTPSReader(reader);
      return;
    }

    auto entry = std::make_unique<ReaderEntry>();
    entry->history = std::move(history);
    entry->reader = reader;
    entry->listener = std::move(listener);
    readers_.emplace(key, std::move(entry));
  }

  void OnMessage(const std::string& key,
                 const std::shared_ptr<std::string>& bytes,
                 const MessageInfo& message_info);

  std::mutex participant_mutex_;
  rtps::ParticipantPtr participant_;

  std::mutex readers_mutex_;
  std::unordered_map<std::string, std::unique_ptr<ReaderEntry>> readers_;

  std::mutex listeners_mutex_;
  std::unordered_map<
      std::string, std::unordered_map<std::uint64_t, RawCallback>>
      listeners_;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_DISPATCHER_RTPS_DISPATCHER_H_
