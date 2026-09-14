#pragma once

#ifndef CYBER_TRANSPORT_RTPS_ATTRIBUTES_FILLER_H_
#define CYBER_TRANSPORT_RTPS_ATTRIBUTES_FILLER_H_

#include <algorithm>
#include <cstdint>
#include <string>

#include <fastrtps/attributes/TopicAttributes.h>
#include <fastrtps/qos/ReaderQos.h>
#include <fastrtps/qos/WriterQos.h>
#include <fastrtps/rtps/attributes/HistoryAttributes.h>
#include <fastrtps/rtps/attributes/ReaderAttributes.h>
#include <fastrtps/rtps/attributes/WriterAttributes.h>

#include "config/qos_profile.h"

namespace cyber {
namespace transport {
namespace rtps {

inline constexpr std::uint32_t kDefaultFastRtpsPayloadSize =
    1024U * 1024U;

struct RtpsWriterAttributes {
  eprosima::fastrtps::rtps::HistoryAttributes history;
  eprosima::fastrtps::rtps::WriterAttributes writer;
  eprosima::fastrtps::WriterQos qos;
  eprosima::fastrtps::TopicAttributes topic;
};

struct RtpsReaderAttributes {
  eprosima::fastrtps::rtps::HistoryAttributes history;
  eprosima::fastrtps::rtps::ReaderAttributes reader;
  eprosima::fastrtps::ReaderQos qos;
  eprosima::fastrtps::TopicAttributes topic;
};

/**
 * @brief 把项目 QoS 映射成 Fast DDS 2.x 的低层 RTPS 属性。
 *
 * Writer 和 Reader 必须填写一致的 reliability、durability、history 和
 * topicDataType，否则 Fast DDS 的端点发现不会匹配。
 */
inline RtpsWriterAttributes FillWriterAttributes(
    const std::string& channel_name,
    const std::string& message_type,
    const config::QosProfile& qos) {
  RtpsWriterAttributes attributes;

  const std::uint32_t payload_size = std::max(
      kDefaultFastRtpsPayloadSize,
      qos.msg_size + static_cast<std::uint32_t>(sizeof(std::uint64_t) * 4));
  attributes.history.payloadMaxSize = payload_size;
  attributes.history.initialReservedCaches = 1;
  attributes.history.maximumReservedCaches = 64;
  attributes.history.extraReservedCaches = 2;

  const bool reliable =
      qos.reliability !=
      config::QosReliabilityPolicy::kBestEffort;
  attributes.writer.endpoint.reliabilityKind =
      reliable ? eprosima::fastrtps::rtps::RELIABLE
               : eprosima::fastrtps::rtps::BEST_EFFORT;
  attributes.qos.m_reliability.kind =
      reliable
          ? eprosima::fastrtps::RELIABLE_RELIABILITY_QOS
          : eprosima::fastrtps::BEST_EFFORT_RELIABILITY_QOS;

  const bool transient =
      qos.durability ==
      config::QosDurabilityPolicy::kTransientLocal;
  attributes.writer.endpoint.durabilityKind =
      transient ? eprosima::fastrtps::rtps::TRANSIENT_LOCAL
                : eprosima::fastrtps::rtps::VOLATILE;
  attributes.qos.m_durability.kind =
      transient
          ? eprosima::fastrtps::TRANSIENT_LOCAL_DURABILITY_QOS
          : eprosima::fastrtps::VOLATILE_DURABILITY_QOS;

  const bool keep_all =
      qos.history == config::QosHistoryPolicy::kKeepAll;
  attributes.topic.topicKind = eprosima::fastrtps::rtps::NO_KEY;
  attributes.topic.topicName = channel_name.c_str();
  attributes.topic.topicDataType = message_type.c_str();
  attributes.topic.historyQos.kind =
      keep_all ? eprosima::fastrtps::KEEP_ALL_HISTORY_QOS
               : eprosima::fastrtps::KEEP_LAST_HISTORY_QOS;
  attributes.topic.historyQos.depth =
      std::max<std::int32_t>(1, static_cast<std::int32_t>(qos.depth));
  return attributes;
}

inline RtpsReaderAttributes FillReaderAttributes(
    const std::string& channel_name,
    const std::string& message_type,
    const config::QosProfile& qos) {
  RtpsReaderAttributes attributes;

  const std::uint32_t payload_size = std::max(
      kDefaultFastRtpsPayloadSize,
      qos.msg_size + static_cast<std::uint32_t>(sizeof(std::uint64_t) * 4));
  attributes.history.payloadMaxSize = payload_size;
  attributes.history.initialReservedCaches = 1;
  attributes.history.maximumReservedCaches = 64;
  attributes.history.extraReservedCaches = 2;

  const bool reliable =
      qos.reliability !=
      config::QosReliabilityPolicy::kBestEffort;
  attributes.reader.endpoint.reliabilityKind =
      reliable ? eprosima::fastrtps::rtps::RELIABLE
               : eprosima::fastrtps::rtps::BEST_EFFORT;
  attributes.qos.m_reliability.kind =
      reliable
          ? eprosima::fastrtps::RELIABLE_RELIABILITY_QOS
          : eprosima::fastrtps::BEST_EFFORT_RELIABILITY_QOS;

  const bool transient =
      qos.durability ==
      config::QosDurabilityPolicy::kTransientLocal;
  attributes.reader.endpoint.durabilityKind =
      transient ? eprosima::fastrtps::rtps::TRANSIENT_LOCAL
                : eprosima::fastrtps::rtps::VOLATILE;
  attributes.qos.m_durability.kind =
      transient
          ? eprosima::fastrtps::TRANSIENT_LOCAL_DURABILITY_QOS
          : eprosima::fastrtps::VOLATILE_DURABILITY_QOS;

  const bool keep_all =
      qos.history == config::QosHistoryPolicy::kKeepAll;
  attributes.topic.topicKind = eprosima::fastrtps::rtps::NO_KEY;
  attributes.topic.topicName = channel_name.c_str();
  attributes.topic.topicDataType = message_type.c_str();
  attributes.topic.historyQos.kind =
      keep_all ? eprosima::fastrtps::KEEP_ALL_HISTORY_QOS
               : eprosima::fastrtps::KEEP_LAST_HISTORY_QOS;
  attributes.topic.historyQos.depth =
      std::max<std::int32_t>(1, static_cast<std::int32_t>(qos.depth));
  return attributes;
}

}  // namespace rtps
}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_RTPS_ATTRIBUTES_FILLER_H_
