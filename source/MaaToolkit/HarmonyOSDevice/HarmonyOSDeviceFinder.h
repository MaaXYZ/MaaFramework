#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "Common/Conf.h"
#include "HarmonyOSDeviceBuffer.hpp"

MAA_TOOLKIT_NS_BEGIN

class HarmonyOSDeviceFinder
{
public:
    struct Discovery
    {
        // True when at least one candidate hdc executable produced a valid target
        // list. An empty device vector with found=true means "hdc works, no device".
        bool found = false;
        std::vector<HarmonyOSDevice> devices;
    };

    // Searches the local machine for hdc executables (env vars, PATH, known SDK
    // install locations), aggregates every usable candidate and de-duplicates the
    // devices by serial; a failing candidate falls through to the next one.
    static Discovery find();

    // Enumerates online devices through one explicit hdc executable.
    static Discovery find_specified(const std::filesystem::path& hdc_path);

    static std::vector<std::filesystem::path> search_hdc_paths();

private:
    static std::optional<std::vector<std::string>> list_targets(const std::filesystem::path& hdc_path);
    static HarmonyOSDevice probe_device(const std::filesystem::path& hdc_path, const std::string& serial);
};

MAA_TOOLKIT_NS_END
