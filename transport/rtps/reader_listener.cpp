#include "transport/rtps/reader_listener.h"

#include <fastrtps/rtps/common/CacheChange.h>
#include <fastrtps/rtps/history/ReaderHistory.h>
#include <fastrtps/rtps/reader/RTPSReader.h>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

#include "common/global_data.h"

namespace cyber {
namespace transport {
namespace rtps {
namespace {

std::uint64_t SequenceToUint(
    const eprosima::fastrtps::rtps::SequenceNumber_t& sequence) {
  return (static_cast<std::uint64_t>(
              static_cast<std::uint32_t>(sequence.high))
          << 32U) |
         sequence.low;
}

std::uint64_t SenderIdFromChange(
    const eprosima::fastrtps::rtps::CacheChange_t& change) {
  std::uint64_t sender_id = 0;
  const auto& related_guid =
      change.write_params.related_sample_identity().writer_guid();
  for (std::size_t index = 0; index < sizeof(sender_id); ++index) {
    sender_id |= static_cast<std::uint64_t>(
                     related_guid.guidPrefix.value[index])
                 << (index * 8U);
  }
  if (sender_id != 0) {
    return sender_id;
  }

  const std::string guid_bytes(
      reinterpret_cast<const char*>(&change.writerGUID),
      sizeof(change.writerGUID));
  return common::GlobalData::GenerateHashId(guid_bytes);
}

std::uint64_t SequenceFromChange(
    const eprosima::fastrtps::rtps::CacheChange_t& change) {
  const auto& related = change.write_params.related_sample_identity();
  if (related.sequence_number() !=
      eprosima::fastrtps::rtps::SequenceNumber_t::unknown()) {
    const std::uint64_t related_sequence =
        SequenceToUint(related.sequence_number());
    if (related_sequence != 0) {
      return related_sequence;
    }
  }
  return SequenceToUint(change.sequenceNumber);
}

}  // namespace

RtpsReaderListener::RtpsReaderListener(Callback callback)
    : callback_(std::move(callback)) {}

void RtpsReaderListener::onNewCacheChangeAdded(
    eprosima::fastrtps::rtps::RTPSReader* reader,
    const eprosima::fastrtps::rtps::CacheChange_t* const change) {
  if (reader == nullptr || change == nullptr ||
      change->serializedPayload.data == nullptr ||
      change->serializedPayload.length == 0) {
    return;
  }

  auto bytes = std::make_shared<std::string>(
      reinterpret_cast<const char*>(change->serializedPayload.data),
      change->serializedPayload.length);

  MessageInfo info;
  info.set_sender_id(SenderIdFromChange(*change));
  info.set_seq_num(SequenceFromChange(*change));
  const auto now = std::chrono::steady_clock::now()
                       .time_since_epoch()
                       .count();
  info.set_timestamp_ns(static_cast<std::uint64_t>(now));

  // 先复制 payload，再回调，最后从 ReaderHistory 删除，防止历史缓存持续增长。
  if (callback_) {
    callback_(bytes, info);
  }

  if (reader->getHistory() != nullptr) {
    reader->getHistory()->remove_change(
        const_cast<eprosima::fastrtps::rtps::CacheChange_t*>(change));
  }
}

}  // namespace rtps
}  // namespace transport
}  // namespace cyber
