#include "transport/rtps/participant.h"

#include <fastrtps/rtps/RTPSDomain.h>
#include <fastrtps/rtps/attributes/RTPSParticipantAttributes.h>
#include <fastrtps/utils/IPLocator.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>

namespace cyber {
namespace transport {
namespace rtps {
namespace {

std::uint32_t ReadDomainId() {
  const char* value = std::getenv("CYBER_DDS_DOMAIN");
  if (value == nullptr) {
    return 0;
  }
  try {
    const unsigned long domain = std::stoul(value);
    if (domain <= 232UL) {
      return static_cast<std::uint32_t>(domain);
    }
  } catch (...) {
  }
  return 0;
}

}  // namespace

Participant::Participant(std::string name)
    : name_(std::move(name)) {}

Participant::~Participant() { Shutdown(); }

eprosima::fastrtps::rtps::RTPSParticipant* Participant::Get() {
  if (IsShutdown()) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (participant_ == nullptr) {
    Create();
  }
  return participant_;
}

bool Participant::Create() {
  using eprosima::fastrtps::rtps::Locator_t;
  using eprosima::fastrtps::rtps::IPLocator;
  using eprosima::fastrtps::rtps::RTPSParticipantAttributes;

  RTPSParticipantAttributes attributes;
  attributes.setName(name_.c_str());
  attributes.builtin.use_WriterLivelinessProtocol = true;
  attributes.builtin.discovery_config.use_SIMPLE_EndpointDiscoveryProtocol =
      true;
  attributes.builtin.discovery_config.discoveryProtocol =
      eprosima::fastrtps::rtps::DiscoveryProtocol::SIMPLE;

  Locator_t unicast;
  unicast.kind = LOCATOR_KIND_UDPv4;
  IPLocator::setIPv4(unicast, "127.0.0.1");
  attributes.defaultUnicastLocatorList.push_back(unicast);
  attributes.builtin.metatrafficUnicastLocatorList.push_back(unicast);

  Locator_t multicast;
  multicast.kind = LOCATOR_KIND_UDPv4;
  IPLocator::setIPv4(multicast, "239.255.0.1");
  attributes.defaultMulticastLocatorList.push_back(multicast);
  attributes.builtin.metatrafficMulticastLocatorList.push_back(multicast);

  participant_ =
      eprosima::fastrtps::rtps::RTPSDomain::createParticipant(
          ReadDomainId(), attributes, nullptr);
  return participant_ != nullptr;
}

void Participant::Shutdown() {
  if (shutdown_.exchange(true, std::memory_order_acq_rel)) {
    return;
  }

  std::lock_guard<std::mutex> lock(mutex_);
  if (participant_ != nullptr) {
    eprosima::fastrtps::rtps::RTPSDomain::removeRTPSParticipant(
        participant_);
    participant_ = nullptr;
  }
}

}  // namespace rtps
}  // namespace transport
}  // namespace cyber
