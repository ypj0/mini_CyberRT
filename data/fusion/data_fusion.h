#pragma once

#ifndef CYBER_DATA_FUSION_DATA_FUSION_H_
#define CYBER_DATA_FUSION_DATA_FUSION_H_

#include <cstdint>
#include <memory>

#include "common/types.h"

namespace cyber {
namespace data {
namespace fusion {

/**
 * @brief 多 Channel 数据融合接口。
 *
 * DataVisitor 每次从融合结果缓存中读取一个组合。具体的融合规则由子类决定，
 * DataVisitor 只依赖这里的 Fusion 接口。
 */
template <typename M0, typename M1 = NullType, typename M2 = NullType,
          typename M3 = NullType>
class DataFusion {
 public:
  virtual ~DataFusion() = default;

  virtual bool Fusion(std::uint64_t* index, std::shared_ptr<M0>& message0,
                      std::shared_ptr<M1>& message1,
                      std::shared_ptr<M2>& message2,
                      std::shared_ptr<M3>& message3) = 0;
};

template <typename M0, typename M1, typename M2>
class DataFusion<M0, M1, M2, NullType> {
 public:
  virtual ~DataFusion() = default;

  virtual bool Fusion(std::uint64_t* index, std::shared_ptr<M0>& message0,
                      std::shared_ptr<M1>& message1,
                      std::shared_ptr<M2>& message2) = 0;
};

template <typename M0, typename M1>
class DataFusion<M0, M1, NullType, NullType> {
 public:
  virtual ~DataFusion() = default;

  virtual bool Fusion(std::uint64_t* index, std::shared_ptr<M0>& message0,
                      std::shared_ptr<M1>& message1) = 0;
};

}  // namespace fusion
}  // namespace data
}  // namespace cyber

#endif  // CYBER_DATA_FUSION_DATA_FUSION_H_
