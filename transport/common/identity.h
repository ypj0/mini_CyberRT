#pragma once

#ifndef CYBER_TRANSPORT_COMMON_IDENTITY_H_
#define CYBER_TRANSPORT_COMMON_IDENTITY_H_

#include <cstdint>
#include <string>

#include "common/global_data.h"
#include "config/role_attributes.h"

namespace cyber {
namespace transport {

/**
 * @brief Transport 端点的身份标识。
 *
 * 优先使用 RoleAttributes 已经分配的 id；未设置时根据 Node、Channel、进程和
 * 对象地址生成一个局部唯一值，避免两个端点使用相同的 sender_id。
 */
class Identity {
 public:
  explicit Identity(const config::RoleAttributes& attr) {
    if (attr.id != 0) {
      hash_ = attr.id;
      return;
    }

    const auto address =
        common::GlobalData::GenerateHashId(
            attr.node_name + ":" + attr.channel_name);
    hash_ = common::GlobalData::GenerateHashId(
        std::to_string(address) + ":" +
        std::to_string(reinterpret_cast<std::uintptr_t>(this)));
  }

  std::uint64_t HashValue() const noexcept { return hash_; }

 private:
  std::uint64_t hash_ = 0;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_COMMON_IDENTITY_H_
