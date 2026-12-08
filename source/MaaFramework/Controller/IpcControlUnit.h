#pragma once

#include <memory>

#include "Common/Conf.h"
#include "MaaControlUnit/ControlUnitAPI.h"

MAA_CTRL_NS_BEGIN

std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> create_ipc_control_unit(const char* connection);

MAA_CTRL_NS_END
