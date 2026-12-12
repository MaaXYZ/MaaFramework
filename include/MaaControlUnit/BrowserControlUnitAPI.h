#pragma once

#include "MaaControlUnit/ControlUnitAPI.h"

extern "C"
{
    MAA_CONTROL_UNIT_API const char* MaaBrowserControlUnitGetVersion();

    MAA_CONTROL_UNIT_API MaaBrowserControlUnitHandle MaaBrowserControlUnitCreate(
        MaaBrowserConnectionMode mode, const char* target_id, MaaBrowserInputMethod input_method, const char* config);

    MAA_CONTROL_UNIT_API void MaaBrowserControlUnitDestroy(MaaBrowserControlUnitHandle handle);
}
