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

    /**
     * @brief Run hdc tconn for the given serial with a bounded timeout.
     *
     * A true return only means the command completed; callers must verify the
     * target by re-listing devices (e.g., via HarmonyOSControlUnitAPI::find_device()).
     * This optional symbol was added for emulator target recovery; plugins built
     * against the older API do not export it, and loaders must treat a missing
     * symbol as unsupported.
     */
    MAA_CONTROL_UNIT_API MaaBool
        MaaHarmonyOSControlUnitTryConnectTarget(MaaHarmonyOSControlUnitHandle handle, const char* serial, int64_t timeout_ms);

    MAA_CONTROL_UNIT_API void MaaHarmonyOSControlUnitDestroy(MaaHarmonyOSControlUnitHandle handle);

#ifdef __cplusplus
}
#endif
