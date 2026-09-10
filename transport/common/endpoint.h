#pragma once

#ifndef CYBER_TRANSPORT_COMMON_ENDPOINT_H_
#define CYBER_TRANSPORT_COMMON_ENDPOINT_H_

#include <cstdint>

#include "config/role_attributes.h"
#include "transport/common/identity.h"

namespace cyber {
namespace transport {

class Endpoint {
 public:
  explicit Endpoint(const config::RoleAttributes& attr)
      : attr_(attr), id_(attr) {}
  virtual ~Endpoint() = default;

  const Identity& id() const noexcept { return id_; }
  const config::RoleAttributes& attributes() const noexcept { return attr_; }

 protected:
  config::RoleAttributes attr_;
  Identity id_;
};

}  // namespace transport
}  // namespace cyber

#endif  // CYBER_TRANSPORT_COMMON_ENDPOINT_H_
