#include "MaaControlUnit/BrowserControlUnitAPI.h"

#include <ixwebsocket/IXNetSystem.h>

#include "MaaUtils/Logger.h"
#include "Manager/BrowserControlUnitMgr.h"

const char* MaaBrowserControlUnitGetVersion()
{
    return MAA_VERSION;
}

MaaBrowserControlUnitHandle MaaBrowserControlUnitCreate(
    MaaBrowserConnectionMode mode,
    const char* target_id,
    MaaBrowserInputMethod input_method,
    const char* config)
{
    if (!target_id || !config || (mode == MaaBrowserConnectionMode_Launch && *target_id)
        || (input_method != MaaBrowserInputMethod_Mouse && input_method != MaaBrowserInputMethod_Touch)) {
        LogError << "Invalid browser parameters or unsupported connection mode";
        return nullptr;
    }
    if (!ix::initNetSystem()) {
        return nullptr;
    }
    try {
        auto options = MAA_CTRL_UNIT_NS::BrowserConfig::parse(mode, config);
        if (!options) {
            ix::uninitNetSystem();
            LogError << "Invalid browser config";
            return nullptr;
        }
        return new MAA_CTRL_UNIT_NS::BrowserControlUnitMgr(target_id, input_method, std::move(*options));
    }
    catch (const std::exception&) {
        ix::uninitNetSystem();
        LogError << "Failed to create browser control unit";
        return nullptr;
    }
}

void MaaBrowserControlUnitDestroy(MaaBrowserControlUnitHandle handle)
{
    if (handle) {
        delete handle;
        ix::uninitNetSystem();
    }
}
