#pragma once

#ifndef CYBER_INIT_H_
#define CYBER_INIT_H_

#include <memory>
#include <string>

#include "node/node.h"
#include "state.h"

namespace cyber {

bool Init(const char* binary_name);
void Clear();

std::unique_ptr<Node> CreateNode(
    const std::string& node_name,
    const std::string& name_space);

}  // namespace cyber

#endif  // CYBER_INIT_H_
