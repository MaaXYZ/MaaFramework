#include "MaaControlUnit/HarmonyOSControlUnitAPI.h"

#include <chrono>
#include <memory>

#include <meojson/json.hpp>

#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
#include "Manager/HarmonyOSControlUnitMgr.h"

extern "C"
{
    const char* MaaHarmonyOSControlUnitGetVersion()
    {
        return MAA_VERSION;
    }

    MaaHarmonyOSControlUnitHandle MaaHarmonyOSControlUnitCreate(
        const char* hdc_path,
        const char* hdc_serial,
        MaaHarmonyOSScreencapMethod screencap_methods,
        MaaHarmonyOSInputMethod input_methods,
        const char* config,
        const char* agent_path)
    {
        if (!hdc_path || !hdc_serial || !config || !agent_path) {
            LogError << "hdc_path, hdc_serial, config and agent_path must not be null";
            return nullptr;
        }

        if ((screencap_methods & ~MaaHarmonyOSScreencapMethod_All) != MaaHarmonyOSScreencapMethod_None
            || (input_methods & ~MaaHarmonyOSInputMethod_All) != MaaHarmonyOSInputMethod_None) {
            LogError << "Unknown HarmonyOS method flags";
            return nullptr;
        }

        auto config_json = json::parse(config);
        if (!config_json || !config_json->is_object()) {
            LogError << "HarmonyOS config must be a JSON object";
            return nullptr;
        }

        LogFunc << VAR(hdc_path) << VAR(hdc_serial) << VAR(screencap_methods) << VAR(input_methods) << VAR(config) << VAR(agent_path);

        try {
            return std::make_unique<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitMgr>(
                       MAA_NS::path(hdc_path),
                       hdc_serial,
                       screencap_methods,
                       input_methods,
                       config_json->as_object(),
                       MAA_NS::path(agent_path))
                .release();
        }
        catch (...) {
            LogError << "Failed to create HarmonyOS control unit";
            return nullptr;
        }
    }

    MaaBool MaaHarmonyOSControlUnitTryConnectTarget(MaaHarmonyOSControlUnitHandle handle, const char* serial, int64_t timeout_ms)
    {
        if (!handle || !serial || timeout_ms <= 0) {
            return 0;
        }
        auto* manager = dynamic_cast<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitMgr*>(handle);
        if (!manager) {
            return 0;
        }
        return manager->try_connect_target(serial, std::chrono::milliseconds(timeout_ms)) ? 1 : 0;
    }

    void MaaHarmonyOSControlUnitDestroy(MaaHarmonyOSControlUnitHandle handle)
    {
        LogFunc << VAR_VOIDP(handle);
        delete handle;
    }
}
