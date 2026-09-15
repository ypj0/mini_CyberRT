#include "init.h"

#include <string>

#include "common/global_data.h"
#include "common/log.h"
#include "discovery/topology_manager.h"
#include "state.h"
#include "transport/transport.h"

namespace cyber {

bool Init(const char* binary_name) {
  if (GetState() == STATE_INITIALIZED) {
    return true;
  }

  const std::string log_name =
      binary_name == nullptr || binary_name[0] == '\0'
          ? "cmw.log"
          : std::string(binary_name) + ".log";
  Logger_Init(log_name);
  common::GlobalData::Instance();
  SetState(STATE_INITIALIZED);
  return true;
}

void Clear() {
  if (IsShutdown()) {
    return;
  }
  SetState(STATE_SHUTTING_DOWN);
  if (auto* topology = discovery::TopologyManager::Instance(false);
      topology != nullptr) {
    topology->Shutdown();
  }
  transport::Transport::Instance()->Shutdown();
  SetState(STATE_SHUTDOWN);
}

}  // namespace cyber
