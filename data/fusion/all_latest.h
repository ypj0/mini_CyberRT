#pragma once

#ifndef CYBER_DATA_FUSION_ALL_LATEST_H_
#define CYBER_DATA_FUSION_ALL_LATEST_H_

#include <cstdint>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "common/types.h"
#include "data/channel_buffer.h"
#include "data/fusion/data_fusion.h"

namespace cyber {
namespace data {
namespace fusion {
namespace detail {

template <typename M0>
std::uint64_t FusionOutputCapacity(const ChannelBuffer<M0>& buffer) {
  if (buffer.Buffer() == nullptr) {
    throw std::invalid_argument("AllLatest input buffer is null");
  }
  return buffer.Buffer()->Capacity() - 1U;
}

inline void ValidateDistinctBuffers(
    std::initializer_list<const void*> buffers) {
  const std::vector<const void*> values(buffers);
  for (std::size_t i = 0; i < values.size(); ++i) {
    if (values[i] == nullptr) {
      throw std::invalid_argument("AllLatest input buffer is null");
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (values[i] == values[j]) {
        throw std::invalid_argument(
            "AllLatest input buffers must be different");
      }
    }
  }
}

}  // namespace detail

/**
 * @brief 以第一个 Channel 为主触发器，融合所有 Channel 的最新数据。
 *
 * 原版语义不是“任意 Channel 更新都生成一条组合”：
 * - M1/M2/M3 更新时只更新自己的最新值，不产生融合结果；
 * - M0 更新时读取其他 Channel 当前最新值，生成一条新组合；
 * - 如果其他 Channel 还没有数据，本次 M0 更新不会生成组合。
 *
 * DataVisitor 因此只需要向 DataNotifier 注册 M0 的 Channel。这个规则属于
 * AllLatest 的公开行为，面试和后续组件使用中都容易混淆。
 */
template <typename M0, typename M1 = NullType, typename M2 = NullType,
          typename M3 = NullType>
class AllLatest : public DataFusion<M0, M1, M2, M3> {
  using FusionDataType =
      std::tuple<std::shared_ptr<M0>, std::shared_ptr<M1>,
                 std::shared_ptr<M2>, std::shared_ptr<M3>>;
  using FusionBuffer = CacheBuffer<std::shared_ptr<FusionDataType>>;

 public:
  AllLatest(const ChannelBuffer<M0>& buffer0,
            const ChannelBuffer<M1>& buffer1,
            const ChannelBuffer<M2>& buffer2,
            const ChannelBuffer<M3>& buffer3)
      : buffer_m0_(buffer0),
        buffer_m1_(buffer1),
        buffer_m2_(buffer2),
        buffer_m3_(buffer3),
        buffer_fusion_(
            buffer0.channel_id(),
            std::make_shared<FusionBuffer>(
                detail::FusionOutputCapacity(buffer0))) {
    detail::ValidateDistinctBuffers(
        {buffer_m0_.Buffer().get(), buffer_m1_.Buffer().get(),
         buffer_m2_.Buffer().get(), buffer_m3_.Buffer().get()});

    buffer_m0_.Buffer()->SetFusionCallback(
        [this](const std::shared_ptr<M0>& message0) {
          std::shared_ptr<M1> message1;
          std::shared_ptr<M2> message2;
          std::shared_ptr<M3> message3;
          if (!buffer_m1_.Latest(message1) ||
              !buffer_m2_.Latest(message2) ||
              !buffer_m3_.Latest(message3)) {
            return;
          }

          auto fused = std::make_shared<FusionDataType>(
              message0, message1, message2, message3);
          std::lock_guard<std::mutex> lock(
              buffer_fusion_.Buffer()->Mutex());
          buffer_fusion_.Buffer()->Fill(fused);
        });
  }

  ~AllLatest() override { ClearTriggerCallback(); }

  bool Fusion(std::uint64_t* index, std::shared_ptr<M0>& message0,
              std::shared_ptr<M1>& message1,
              std::shared_ptr<M2>& message2,
              std::shared_ptr<M3>& message3) override {
    std::shared_ptr<FusionDataType> fused;
    if (!buffer_fusion_.Fetch(index, fused) || fused == nullptr) {
      return false;
    }

    message0 = std::get<0>(*fused);
    message1 = std::get<1>(*fused);
    message2 = std::get<2>(*fused);
    message3 = std::get<3>(*fused);
    return true;
  }

 private:
  void ClearTriggerCallback() {
    auto buffer = buffer_m0_.Buffer();
    if (buffer == nullptr) {
      return;
    }
    // 回调可能在 DataDispatcher::Fill 持有该锁时执行。销毁融合对象前必须
    // 获取同一把锁，确保回调已经结束，再清空其中捕获的 this 指针。
    std::lock_guard<std::mutex> lock(buffer->Mutex());
    buffer->SetFusionCallback({});
  }

  ChannelBuffer<M0> buffer_m0_;
  ChannelBuffer<M1> buffer_m1_;
  ChannelBuffer<M2> buffer_m2_;
  ChannelBuffer<M3> buffer_m3_;
  ChannelBuffer<FusionDataType> buffer_fusion_;
};

template <typename M0, typename M1, typename M2>
class AllLatest<M0, M1, M2, NullType>
    : public DataFusion<M0, M1, M2, NullType> {
  using FusionDataType =
      std::tuple<std::shared_ptr<M0>, std::shared_ptr<M1>,
                 std::shared_ptr<M2>>;
  using FusionBuffer = CacheBuffer<std::shared_ptr<FusionDataType>>;

 public:
  AllLatest(const ChannelBuffer<M0>& buffer0,
            const ChannelBuffer<M1>& buffer1,
            const ChannelBuffer<M2>& buffer2)
      : buffer_m0_(buffer0),
        buffer_m1_(buffer1),
        buffer_m2_(buffer2),
        buffer_fusion_(
            buffer0.channel_id(),
            std::make_shared<FusionBuffer>(
                detail::FusionOutputCapacity(buffer0))) {
    detail::ValidateDistinctBuffers(
        {buffer_m0_.Buffer().get(), buffer_m1_.Buffer().get(),
         buffer_m2_.Buffer().get()});

    buffer_m0_.Buffer()->SetFusionCallback(
        [this](const std::shared_ptr<M0>& message0) {
          std::shared_ptr<M1> message1;
          std::shared_ptr<M2> message2;
          if (!buffer_m1_.Latest(message1) ||
              !buffer_m2_.Latest(message2)) {
            return;
          }

          auto fused =
              std::make_shared<FusionDataType>(message0, message1, message2);
          std::lock_guard<std::mutex> lock(
              buffer_fusion_.Buffer()->Mutex());
          buffer_fusion_.Buffer()->Fill(fused);
        });
  }

  ~AllLatest() override { ClearTriggerCallback(); }

  bool Fusion(std::uint64_t* index, std::shared_ptr<M0>& message0,
              std::shared_ptr<M1>& message1,
              std::shared_ptr<M2>& message2) override {
    std::shared_ptr<FusionDataType> fused;
    if (!buffer_fusion_.Fetch(index, fused) || fused == nullptr) {
      return false;
    }

    message0 = std::get<0>(*fused);
    message1 = std::get<1>(*fused);
    message2 = std::get<2>(*fused);
    return true;
  }

 private:
  void ClearTriggerCallback() {
    auto buffer = buffer_m0_.Buffer();
    if (buffer == nullptr) {
      return;
    }
    std::lock_guard<std::mutex> lock(buffer->Mutex());
    buffer->SetFusionCallback({});
  }

  ChannelBuffer<M0> buffer_m0_;
  ChannelBuffer<M1> buffer_m1_;
  ChannelBuffer<M2> buffer_m2_;
  ChannelBuffer<FusionDataType> buffer_fusion_;
};

template <typename M0, typename M1>
class AllLatest<M0, M1, NullType, NullType>
    : public DataFusion<M0, M1, NullType, NullType> {
  using FusionDataType =
      std::tuple<std::shared_ptr<M0>, std::shared_ptr<M1>>;
  using FusionBuffer = CacheBuffer<std::shared_ptr<FusionDataType>>;

 public:
  AllLatest(const ChannelBuffer<M0>& buffer0,
            const ChannelBuffer<M1>& buffer1)
      : buffer_m0_(buffer0),
        buffer_m1_(buffer1),
        buffer_fusion_(
            buffer0.channel_id(),
            std::make_shared<FusionBuffer>(
                detail::FusionOutputCapacity(buffer0))) {
    detail::ValidateDistinctBuffers(
        {buffer_m0_.Buffer().get(), buffer_m1_.Buffer().get()});

    buffer_m0_.Buffer()->SetFusionCallback(
        [this](const std::shared_ptr<M0>& message0) {
          std::shared_ptr<M1> message1;
          if (!buffer_m1_.Latest(message1)) {
            return;
          }

          auto fused =
              std::make_shared<FusionDataType>(message0, message1);
          std::lock_guard<std::mutex> lock(
              buffer_fusion_.Buffer()->Mutex());
          buffer_fusion_.Buffer()->Fill(fused);
        });
  }

  ~AllLatest() override { ClearTriggerCallback(); }

  bool Fusion(std::uint64_t* index, std::shared_ptr<M0>& message0,
              std::shared_ptr<M1>& message1) override {
    std::shared_ptr<FusionDataType> fused;
    if (!buffer_fusion_.Fetch(index, fused) || fused == nullptr) {
      return false;
    }

    message0 = std::get<0>(*fused);
    message1 = std::get<1>(*fused);
    return true;
  }

 private:
  void ClearTriggerCallback() {
    auto buffer = buffer_m0_.Buffer();
    if (buffer == nullptr) {
      return;
    }
    std::lock_guard<std::mutex> lock(buffer->Mutex());
    buffer->SetFusionCallback({});
  }

  ChannelBuffer<M0> buffer_m0_;
  ChannelBuffer<M1> buffer_m1_;
  ChannelBuffer<FusionDataType> buffer_fusion_;
};

}  // namespace fusion
}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_FUSION_ALL_LATEST_H_
