#pragma once

#ifndef CYBER_DATA_DATA_VISITOR_H_
#define CYBER_DATA_DATA_VISITOR_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include "common/types.h"
#include "data/channel_buffer.h"
#include "data/data_dispatcher.h"
#include "data/data_visitor_base.h"
#include "data/fusion/all_latest.h"
#include "data/fusion/data_fusion.h"

namespace cyber {
namespace data {

struct VisitorConfig {
  VisitorConfig(std::uint64_t id, std::uint32_t size)
      : channel_id(id), queue_size(size) {}

  std::uint64_t channel_id;
  std::uint32_t queue_size;
};

template <typename T>
using BufferType = CacheBuffer<std::shared_ptr<T>>;

namespace detail {

inline const VisitorConfig& GetVisitorConfig(
    const std::vector<VisitorConfig>& configs, const std::size_t index) {
  if (index >= configs.size()) {
    throw std::invalid_argument(
        "DataVisitor config count does not match message count");
  }
  return configs[index];
}

}  // namespace detail

/**
 * @brief 一个订阅者向 Data 层读取消息的统一入口。
 *
 * DataVisitor 在构造时完成三件事：
 * 1. 为每个 Channel 创建独立的 CacheBuffer 和 ChannelBuffer；
 * 2. 把缓存注册到对应类型的 DataDispatcher；
 * 3. 把通知对象注册到主 Channel 的 DataNotifier。
 *
 * 单 Channel 时，TryFetch 直接从自己的 ChannelBuffer 读取；多 Channel 时，
 * AllLatest 会在主 Channel 新数据到达时融合其他 Channel 的最新值，TryFetch
 * 再读取融合结果。
 */
template <typename M0, typename M1 = NullType, typename M2 = NullType,
          typename M3 = NullType>
class DataVisitor : public DataVisitorBase {
 public:
  explicit DataVisitor(const std::vector<VisitorConfig>& configs)
      : buffer_m0_(detail::GetVisitorConfig(configs, 0).channel_id,
                   std::make_shared<BufferType<M0>>(
                       detail::GetVisitorConfig(configs, 0).queue_size)),
        buffer_m1_(detail::GetVisitorConfig(configs, 1).channel_id,
                   std::make_shared<BufferType<M1>>(
                       detail::GetVisitorConfig(configs, 1).queue_size)),
        buffer_m2_(detail::GetVisitorConfig(configs, 2).channel_id,
                   std::make_shared<BufferType<M2>>(
                       detail::GetVisitorConfig(configs, 2).queue_size)),
        buffer_m3_(detail::GetVisitorConfig(configs, 3).channel_id,
                   std::make_shared<BufferType<M3>>(
                       detail::GetVisitorConfig(configs, 3).queue_size)),
        data_fusion_(std::make_unique<
                     fusion::AllLatest<M0, M1, M2, M3>>(
            buffer_m0_, buffer_m1_, buffer_m2_, buffer_m3_)) {
    EnsureDistinctChannels();

    // 先注册通知器，再注册主缓存，避免“数据已经写入但通知器还没注册”的
    // 窄窗口。其他 Channel 只提供最新值，不负责触发融合结果。
    data_notifier_->AddNotifier(buffer_m0_.channel_id(), notifier_);
    DataDispatcher<M3>::Instance()->AddBuffer(buffer_m3_);
    DataDispatcher<M2>::Instance()->AddBuffer(buffer_m2_);
    DataDispatcher<M1>::Instance()->AddBuffer(buffer_m1_);
    DataDispatcher<M0>::Instance()->AddBuffer(buffer_m0_);
  }

  ~DataVisitor() override {
    data_fusion_.reset();
    DataDispatcher<M3>::Instance()->RemoveBuffer(buffer_m3_);
    DataDispatcher<M2>::Instance()->RemoveBuffer(buffer_m2_);
    DataDispatcher<M1>::Instance()->RemoveBuffer(buffer_m1_);
    DataDispatcher<M0>::Instance()->RemoveBuffer(buffer_m0_);
    if (data_notifier_ != nullptr) {
      data_notifier_->RemoveNotifier(buffer_m0_.channel_id(), notifier_);
    }
  }

  bool TryFetch(std::shared_ptr<M0>& message0,
                std::shared_ptr<M1>& message1,
                std::shared_ptr<M2>& message2,
                std::shared_ptr<M3>& message3) {
    if (data_fusion_ != nullptr &&
        data_fusion_->Fusion(&next_msg_index_, message0, message1, message2,
                             message3)) {
      ++next_msg_index_;
      return true;
    }
    return false;
  }

 private:
  void EnsureDistinctChannels() const {
    const std::uint64_t id0 = buffer_m0_.channel_id();
    const std::uint64_t id1 = buffer_m1_.channel_id();
    const std::uint64_t id2 = buffer_m2_.channel_id();
    const std::uint64_t id3 = buffer_m3_.channel_id();
    if (id0 == id1 || id0 == id2 || id0 == id3 || id1 == id2 ||
        id1 == id3 || id2 == id3) {
      throw std::invalid_argument(
          "A DataVisitor requires different channel IDs");
    }
  }

  // 缓存必须先于融合对象构造；data_fusion_ 声明在最后，因此析构时会先于
  // 缓存销毁，保证融合回调清除后再释放它引用的 ChannelBuffer。
  ChannelBuffer<M0> buffer_m0_;
  ChannelBuffer<M1> buffer_m1_;
  ChannelBuffer<M2> buffer_m2_;
  ChannelBuffer<M3> buffer_m3_;
  std::unique_ptr<fusion::DataFusion<M0, M1, M2, M3>> data_fusion_;
};

template <typename M0, typename M1, typename M2>
class DataVisitor<M0, M1, M2, NullType> : public DataVisitorBase {
 public:
  explicit DataVisitor(const std::vector<VisitorConfig>& configs)
      : buffer_m0_(detail::GetVisitorConfig(configs, 0).channel_id,
                   std::make_shared<BufferType<M0>>(
                       detail::GetVisitorConfig(configs, 0).queue_size)),
        buffer_m1_(detail::GetVisitorConfig(configs, 1).channel_id,
                   std::make_shared<BufferType<M1>>(
                       detail::GetVisitorConfig(configs, 1).queue_size)),
        buffer_m2_(detail::GetVisitorConfig(configs, 2).channel_id,
                   std::make_shared<BufferType<M2>>(
                       detail::GetVisitorConfig(configs, 2).queue_size)),
        data_fusion_(
            std::make_unique<fusion::AllLatest<M0, M1, M2>>(
                buffer_m0_, buffer_m1_, buffer_m2_)) {
    EnsureDistinctChannels();
    data_notifier_->AddNotifier(buffer_m0_.channel_id(), notifier_);
    DataDispatcher<M2>::Instance()->AddBuffer(buffer_m2_);
    DataDispatcher<M1>::Instance()->AddBuffer(buffer_m1_);
    DataDispatcher<M0>::Instance()->AddBuffer(buffer_m0_);
  }

  ~DataVisitor() override {
    data_fusion_.reset();
    DataDispatcher<M2>::Instance()->RemoveBuffer(buffer_m2_);
    DataDispatcher<M1>::Instance()->RemoveBuffer(buffer_m1_);
    DataDispatcher<M0>::Instance()->RemoveBuffer(buffer_m0_);
    if (data_notifier_ != nullptr) {
      data_notifier_->RemoveNotifier(buffer_m0_.channel_id(), notifier_);
    }
  }

  bool TryFetch(std::shared_ptr<M0>& message0,
                std::shared_ptr<M1>& message1,
                std::shared_ptr<M2>& message2) {
    if (data_fusion_ != nullptr &&
        data_fusion_->Fusion(&next_msg_index_, message0, message1, message2)) {
      ++next_msg_index_;
      return true;
    }
    return false;
  }

 private:
  void EnsureDistinctChannels() const {
    const std::uint64_t id0 = buffer_m0_.channel_id();
    const std::uint64_t id1 = buffer_m1_.channel_id();
    const std::uint64_t id2 = buffer_m2_.channel_id();
    if (id0 == id1 || id0 == id2 || id1 == id2) {
      throw std::invalid_argument(
          "A DataVisitor requires different channel IDs");
    }
  }

  ChannelBuffer<M0> buffer_m0_;
  ChannelBuffer<M1> buffer_m1_;
  ChannelBuffer<M2> buffer_m2_;
  std::unique_ptr<fusion::DataFusion<M0, M1, M2>> data_fusion_;
};

template <typename M0, typename M1>
class DataVisitor<M0, M1, NullType, NullType> : public DataVisitorBase {
 public:
  explicit DataVisitor(const std::vector<VisitorConfig>& configs)
      : buffer_m0_(detail::GetVisitorConfig(configs, 0).channel_id,
                   std::make_shared<BufferType<M0>>(
                       detail::GetVisitorConfig(configs, 0).queue_size)),
        buffer_m1_(detail::GetVisitorConfig(configs, 1).channel_id,
                   std::make_shared<BufferType<M1>>(
                       detail::GetVisitorConfig(configs, 1).queue_size)),
        data_fusion_(std::make_unique<fusion::AllLatest<M0, M1>>(
            buffer_m0_, buffer_m1_)) {
    if (buffer_m0_.channel_id() == buffer_m1_.channel_id()) {
      throw std::invalid_argument(
          "A DataVisitor requires different channel IDs");
    }

    data_notifier_->AddNotifier(buffer_m0_.channel_id(), notifier_);
    DataDispatcher<M1>::Instance()->AddBuffer(buffer_m1_);
    DataDispatcher<M0>::Instance()->AddBuffer(buffer_m0_);
  }

  ~DataVisitor() override {
    data_fusion_.reset();
    DataDispatcher<M1>::Instance()->RemoveBuffer(buffer_m1_);
    DataDispatcher<M0>::Instance()->RemoveBuffer(buffer_m0_);
    if (data_notifier_ != nullptr) {
      data_notifier_->RemoveNotifier(buffer_m0_.channel_id(), notifier_);
    }
  }

  bool TryFetch(std::shared_ptr<M0>& message0,
                std::shared_ptr<M1>& message1) {
    if (data_fusion_ != nullptr &&
        data_fusion_->Fusion(&next_msg_index_, message0, message1)) {
      ++next_msg_index_;
      return true;
    }
    return false;
  }

 private:
  ChannelBuffer<M0> buffer_m0_;
  ChannelBuffer<M1> buffer_m1_;
  std::unique_ptr<fusion::DataFusion<M0, M1>> data_fusion_;
};

template <typename M0>
class DataVisitor<M0, NullType, NullType, NullType> : public DataVisitorBase {
 public:
  explicit DataVisitor(const VisitorConfig& config)
      : DataVisitor(config.channel_id, config.queue_size) {}

  DataVisitor(const std::uint64_t channel_id,
              const std::uint32_t queue_size)
      : buffer_(channel_id,
                std::make_shared<BufferType<M0>>(queue_size)) {
    // 先注册通知器再注册缓存，避免缓存已经可能被分发时还没有读取通知。
    data_notifier_->AddNotifier(channel_id, notifier_);
    DataDispatcher<M0>::Instance()->AddBuffer(buffer_);
  }

  ~DataVisitor() override {
    DataDispatcher<M0>::Instance()->RemoveBuffer(buffer_);
    if (data_notifier_ != nullptr) {
      data_notifier_->RemoveNotifier(buffer_.channel_id(), notifier_);
    }
  }

  bool TryFetch(std::shared_ptr<M0>& message) {
    if (buffer_.Fetch(&next_msg_index_, message)) {
      ++next_msg_index_;
      return true;
    }
    return false;
  }

 private:
  ChannelBuffer<M0> buffer_;
};

}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_DATA_VISITOR_H_
