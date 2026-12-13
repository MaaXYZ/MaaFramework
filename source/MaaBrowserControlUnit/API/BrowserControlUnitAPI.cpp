#include "MaaControlUnit/BrowserControlUnitAPI.h"

#include <ixwebsocket/IXNetSystem.h>

#include "LibraryHolder/BrowserPage.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/ScopeLeave.hpp"
#include "Manager/BrowserControlUnitMgr.h"

const char* MaaBrowserControlUnitGetVersion()
{
    return MAA_VERSION;
}

MaaBrowserControlUnitHandle
    MaaBrowserControlUnitCreate(const char* target_id, const MaaBrowserConnection* connection, MaaBrowserInputMethod input_method)
{
    const bool launch = connection && connection->mode == MaaBrowserConnectionMode_Launch;
    const bool has_target = target_id && *target_id;
    if (launch == has_target || (input_method != MaaBrowserInputMethod_Mouse && input_method != MaaBrowserInputMethod_Touch)) {
        LogError << "Invalid browser target or input method";
        return nullptr;
    }
    if (!ix::initNetSystem()) {
        return nullptr;
    }
    try {
        auto options = MAA_CTRL_UNIT_NS::BrowserConfig::parse(connection);
        if (!options) {
            ix::uninitNetSystem();
            LogError << "Invalid browser config";
            return nullptr;
        }
        return new MAA_CTRL_UNIT_NS::BrowserControlUnitMgr(target_id ? target_id : "", input_method, std::move(*options));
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

MaaBool MaaBrowserControlUnitFindPages(const MaaBrowserConnection* connection, MaaBrowserPageCallback callback, void* arg)
{
    if (!callback || (connection && connection->mode == MaaBrowserConnectionMode_Launch) || !ix::initNetSystem()) {
        return false;
    }
    OnScopeLeave([] { ix::uninitNetSystem(); });
    try {
        auto config = MAA_CTRL_UNIT_NS::BrowserConfig::parse(connection);
        MAA_CTRL_UNIT_NS::CdpClient client;
        if (!config || !config->open_existing(client)) {
            return false;
        }
        auto pages = client.list_pages();
        if (!pages) {
            return false;
        }
        for (const auto& page : *pages) {
            callback(page.target_id.c_str(), page.title.c_str(), page.url.c_str(), arg);
        }
        return true;
    }
    catch (const std::exception&) {
        LogError << "Failed to enumerate browser pages";
        return false;
    }
}
