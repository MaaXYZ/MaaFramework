#pragma once

#include "CDP/Endpoint.h"
#include "MaaFramework/MaaDef.h"

MAA_CTRL_UNIT_NS_BEGIN

class CdpClient;

struct BrowserConfig
{
    MaaBrowserConnectionMode mode = MaaBrowserConnectionMode_Attach;
    std::filesystem::path user_data_dir;
    std::filesystem::path executable;
    std::string url;
    bool headless = false;
    int width = 0;
    int height = 0;
    CdpEndpoint endpoint;

    static std::optional<BrowserConfig> parse(const MaaBrowserConnection* connection);
    bool open_existing(CdpClient& client) const;
    const char* mode_name() const;
};

MAA_CTRL_UNIT_NS_END
