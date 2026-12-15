#pragma once

#include "MaaControlUnit/ControlUnitAPI.h"

#ifdef __cplusplus
extern "C"
{
#endif

    MAA_CONTROL_UNIT_API const char* MaaBrowserControlUnitGetVersion();

    MAA_CONTROL_UNIT_API MaaBrowserControlUnitHandle
        MaaBrowserControlUnitCreate(const char* target_id, const MaaBrowserConnection* connection, MaaBrowserInputMethod input_method);

    MAA_CONTROL_UNIT_API void MaaBrowserControlUnitDestroy(MaaBrowserControlUnitHandle handle);

#ifdef __cplusplus
}
#endif
