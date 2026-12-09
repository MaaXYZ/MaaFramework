#pragma once

#include <functional>
#include <string>

#include "MaaControlUnit/ControlUnitAPI.h"
#include "ProviderListener.h"

namespace maa_provider
{
bool can_capture_desktop(MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit);

bool serve(
    std::unique_ptr<ProviderListener> transport,
    MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit,
    const std::string& token,
    const std::string& desktop_uuid,
    const std::function<bool()>& stopped);
}
