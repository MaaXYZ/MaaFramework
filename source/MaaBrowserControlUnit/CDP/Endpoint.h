#pragma once

#include <filesystem>
#include <optional>
#include <string>

#include "MaaControlUnit/MaaControlUnitDef.h"

MAA_CTRL_UNIT_NS_BEGIN

struct CdpEndpoint
{
    std::string host;
    int port = 0;
    std::string path;

    static std::optional<CdpEndpoint> from_profile(const std::filesystem::path& directory);
    static std::optional<CdpEndpoint> parse(const std::string& url);
    bool discover();
    std::string authority() const;
};

MAA_CTRL_UNIT_NS_END
