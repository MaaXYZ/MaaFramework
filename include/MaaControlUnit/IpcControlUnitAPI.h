#pragma once

#include "MaaControlUnit/ControlUnitAPI.h"

#ifdef __cplusplus
extern "C"
{
#endif

    MAA_CONTROL_UNIT_API const char* MaaIpcControlUnitGetVersion();

    MAA_CONTROL_UNIT_API MaaControlUnitHandle MaaIpcControlUnitCreate(const char* connection);

    MAA_CONTROL_UNIT_API void MaaIpcControlUnitDestroy(MaaControlUnitHandle handle);

#ifdef __cplusplus
}
#endif
