#pragma once

#ifndef CYBER_TRANSPORT_RTPS_READER_LISTENER_H_
#define CYBER_TRANSPORT_RTPS_READER_LISTENER_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include <fastrtps/rtps/reader/ReaderListener.h>

#include "transport/message/message_info.h"

namespace cyber {
namespace transport {
namespace rtps {

/**
 * @brief 接收 Fast DDS Reader 回调，并转换成 Transport 的原始字节回调。
 *
 * 字节内容是 message_traits 的 HC 格式。MessageInfo 从 CacheChange 的
 * WriteParams 和 RTPS 序列号恢复，再交给 RtpsDispatcher 做类型解析和分发。
 */
class RtpsReaderListener final
    : public eprosima::fastrtps::rtps::ReaderListener {
 public:
  using Callback = std::function<void(
      const std::shared_ptr<std::string>& bytes,
      const MessageInfo& info)>;

  explicit RtpsReaderListener(Callback callback);
  ~RtpsReaderListener() override = default;

  void onNewCacheChangeAdded(
      eprosima::fastrtps::rtps::RTPSReader* reader,
      const eprosima::fastrtps::rtps::CacheChange_t* const change) override;

 private:
  Callback callback_;
};

}  // namespace rtps
}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_RTPS_READER_LISTENER_H_
