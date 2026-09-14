#pragma once

#ifndef CYBER_TRANSPORT_TRANSMITTER_RTPS_TRANSMITTER_H_
#define CYBER_TRANSPORT_TRANSMITTER_RTPS_TRANSMITTER_H_

#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <fastrtps/rtps/RTPSDomain.h>
#include <fastrtps/rtps/common/CacheChange.h>
#include <fastrtps/rtps/history/WriterHistory.h>
#include <fastrtps/rtps/writer/RTPSWriter.h>

#include "message/message_traits.h"
#include "transport/message/message_info.h"
#include "transport/rtps/attributes_filler.h"
#include "transport/rtps/participant.h"
#include "transport/transmitter/transmitter.h"

namespace cyber {
namespace transport {

/**
 * @brief 基于 Fast DDS 2.x 低层 RTPS API 的发送端。
 *
 * 业务消息先用 message_traits 编码成 HC 字节，再放进 CacheChange_t。
 * sender_id 和消息序号写入 WriteParams 的 related_sample_identity，最终随
 * RTPS CacheChange 到达 ReaderListener，与 CMW 的设计一致。
 */
template <typename MessageT>
class RtpsTransmitter final : public Transmitter<MessageT> {
 public:
  using MessagePtr = std::shared_ptr<MessageT>;

  RtpsTransmitter(const config::RoleAttributes& attr,
                  rtps::ParticipantPtr participant)
      : Transmitter<MessageT>(attr),
        participant_(std::move(participant)) {}

  ~RtpsTransmitter() override { Disable(); }

  void Enable() override {
    if (enabled_.load(std::memory_order_acquire)) {
      return;
    }
    if (participant_ == nullptr || participant_->Get() == nullptr) {
      return;
    }

    const std::string type_name = message::MessageType<MessageT>();
    attributes_ = rtps::FillWriterAttributes(
        this->attr_.channel_name, type_name, this->attr_.qos_profile);

    history_ =
        std::make_unique<eprosima::fastrtps::rtps::WriterHistory>(
            attributes_.history);
    writer_ = eprosima::fastrtps::rtps::RTPSDomain::createRTPSWriter(
        participant_->Get(), attributes_.writer, history_.get(), nullptr);
    if (writer_ == nullptr) {
      history_.reset();
      return;
    }

    if (!participant_->Get()->registerWriter(
            writer_, attributes_.topic, attributes_.qos)) {
      eprosima::fastrtps::rtps::RTPSDomain::removeRTPSWriter(writer_);
      writer_ = nullptr;
      history_.reset();
      return;
    }

    enabled_.store(true, std::memory_order_release);
  }

  void Disable() override {
    if (!enabled_.exchange(false, std::memory_order_acq_rel)) {
      if (writer_ != nullptr) {
        eprosima::fastrtps::rtps::RTPSDomain::removeRTPSWriter(writer_);
        writer_ = nullptr;
        history_.reset();
      }
      return;
    }

    if (writer_ != nullptr) {
      eprosima::fastrtps::rtps::RTPSDomain::removeRTPSWriter(writer_);
      writer_ = nullptr;
    }
    history_.reset();
  }

  bool IsEnabled() const noexcept {
    return enabled_.load(std::memory_order_acquire);
  }

  bool Transmit(const MessagePtr& message,
                const MessageInfo& message_info) override {
    if (!enabled_.load(std::memory_order_acquire) ||
        writer_ == nullptr || history_ == nullptr ||
        message == nullptr) {
      return false;
    }

    const int message_size = message::FullByteSize(*message);
    if (message_size <= 0 ||
        static_cast<std::uint32_t>(message_size) >
            attributes_.history.payloadMaxSize) {
      return false;
    }

    std::vector<char> serialized(
        static_cast<std::size_t>(message_size));
    if (!message::SerializeToHC(
            *message, serialized.data(),
            static_cast<int>(serialized.size()))) {
      return false;
    }

    auto* change = writer_->new_change(
        [size = serialized.size()]() -> std::uint32_t {
          return static_cast<std::uint32_t>(size);
        },
        eprosima::fastrtps::rtps::ALIVE);
    if (change == nullptr) {
      return false;
    }

    change->serializedPayload.length =
        static_cast<std::uint32_t>(serialized.size());
    std::memcpy(change->serializedPayload.data, serialized.data(),
                serialized.size());

    eprosima::fastrtps::rtps::WriteParams write_params;
    auto& related = write_params.related_sample_identity();
    const std::uint64_t sender_id = this->id().HashValue();
    auto& related_prefix =
        related.writer_guid().guidPrefix.value;
    for (std::size_t index = 0; index < sizeof(sender_id); ++index) {
      related_prefix[index] = static_cast<std::uint8_t>(
          (sender_id >> (index * 8U)) & 0xFFU);
    }
    related.sequence_number().high =
        static_cast<std::int32_t>(message_info.seq_num() >> 32U);
    related.sequence_number().low =
        static_cast<std::uint32_t>(message_info.seq_num());

    bool added = history_->add_change(change, write_params);
    if (!added) {
      writer_->remove_older_changes(20);
      added = history_->add_change(change, write_params);
    }
    if (!added) {
      writer_->release_change(change);
    }
    return added;
  }

 private:
  rtps::ParticipantPtr participant_;
  rtps::RtpsWriterAttributes attributes_;
  std::unique_ptr<eprosima::fastrtps::rtps::WriterHistory> history_;
  eprosima::fastrtps::rtps::RTPSWriter* writer_ = nullptr;
  std::atomic<bool> enabled_{false};
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_TRANSMITTER_RTPS_TRANSMITTER_H_
