#include "transport/dispatcher/rtps_dispatcher.h"

#include <utility>
#include <vector>

#include <fastrtps/rtps/RTPSDomain.h>

namespace cyber {
namespace transport {

RtpsDispatcher::~RtpsDispatcher() { Shutdown(); }

void RtpsDispatcher::Shutdown() {
  {
    std::lock_guard<std::mutex> lock(readers_mutex_);
    for (auto& [key, entry] : readers_) {
      (void)key;
      if (entry->reader != nullptr) {
        eprosima::fastrtps::rtps::RTPSDomain::removeRTPSReader(
            entry->reader);
        entry->reader = nullptr;
      }
      entry->history.reset();
      entry->listener.reset();
    }
    readers_.clear();
  }

  {
    std::lock_guard<std::mutex> lock(listeners_mutex_);
    listeners_.clear();
  }

  {
    std::lock_guard<std::mutex> lock(participant_mutex_);
    participant_.reset();
  }
}

void RtpsDispatcher::OnMessage(
    const std::string& key,
    const std::shared_ptr<std::string>& bytes,
    const MessageInfo& message_info) {
  std::vector<RawCallback> callbacks;
  {
    std::lock_guard<std::mutex> lock(listeners_mutex_);
    auto it = listeners_.find(key);
    if (it == listeners_.end()) {
      return;
    }
    callbacks.reserve(it->second.size());
    for (const auto& [endpoint_id, callback] : it->second) {
      (void)endpoint_id;
      callbacks.emplace_back(callback);
    }
  }

  for (const auto& callback : callbacks) {
    callback(bytes, message_info);
  }
}

}  // namespace transport
}  // namespace cyber
