#include "MaaControlUnit/BrowserControlUnitAPI.h"

#include <ixwebsocket/IXNetSystem.h>

#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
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
    if (mode != MaaBrowserConnectionMode_Attach || !target_id || !config
        || (input_method != MaaBrowserInputMethod_Mouse && input_method != MaaBrowserInputMethod_Touch)) {
        LogError << "Invalid browser parameters or unsupported connection mode";
        return nullptr;
    }
    auto options = json::parse(config);
    if (!options || !options->is_object()) {
        return nullptr;
    }
    for (const auto& [key, value] : options->as_object()) {
        if (key != "user_data_dir" || !value.is_string() || value.as_string().find('\0') != std::string::npos) {
            LogError << "Invalid browser config";
            return nullptr;
        }
    }

    if (!ix::initNetSystem()) {
        return nullptr;
    }
    try {
        return new MAA_CTRL_UNIT_NS::BrowserControlUnitMgr(target_id, input_method, MAA_NS::path(options->get("user_data_dir", "")));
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
