#pragma once

#include <functional>
#include <optional>

#include "Common/Conf.h"
#include "MaaControlUnit/BindTargetParam.h"
#include "MaaUtils/SafeWindows.hpp"

MAA_CTRL_UNIT_NS_BEGIN

// A successful Desktop selection contains a null HWND.
std::optional<HWND> resolve_bind_target(const BindTargetParam& target, const std::function<bool()>& cancelled);

MAA_CTRL_UNIT_NS_END
