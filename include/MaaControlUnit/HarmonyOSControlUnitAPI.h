#pragma once

#include "MaaControlUnit/ControlUnitAPI.h"
#include "MaaFramework/MaaDef.h"

#ifdef __cplusplus
extern "C"
{
#endif

    MAA_CONTROL_UNIT_API const char* MaaHarmonyOSControlUnitGetVersion();

    MAA_CONTROL_UNIT_API MaaHarmonyOSControlUnitHandle MaaHarmonyOSControlUnitCreate(
        const char* hdc_path,
        const char* hdc_serial,
        MaaHarmonyOSScreencapMethod screencap_methods,
        MaaHarmonyOSInputMethod input_methods,
        const char* config,
        const char* agent_path);

    MAA_CONTROL_UNIT_API void MaaHarmonyOSControlUnitDestroy(MaaHarmonyOSControlUnitHandle handle);

#ifdef __cplusplus
}
#endif
