// Derived in part from hmnextauto / hmdriver2, Copyright (c) 2024 matrixer, MIT License
#include "HdcDeviceInfo.h"

#include <charconv>
#include <string>
#include <vector>

#include <meojson/json.hpp>

#include "Base/HdcOutput.h"
#include "General/HdcConnection.h"
#include "MaaUtils/Logger.h"

using namespace std::chrono_literals;

namespace
{
std::optional<int> parse_positive_int(std::string_view text)
{
    const std::string stripped = MAA_CTRL_UNIT_NS::hdc_output::trim(text);
    int value = 0;
    const auto [end, error] = std::from_chars(stripped.data(), stripped.data() + stripped.size(), value);
    if (error != std::errc { } || end != stripped.data() + stripped.size() || value <= 0) {
        return std::nullopt;
    }
    return value;
}

std::optional<cv::Size> parse_bounds(std::string_view text)
{
    const std::string bounds = MAA_CTRL_UNIT_NS::hdc_output::trim(text);
    constexpr std::string_view kOrigin = "[0,0][";
    if (!bounds.starts_with(kOrigin) || bounds.back() != ']') {
        return std::nullopt;
    }

    const std::string_view dimensions(bounds.data() + kOrigin.size(), bounds.size() - kOrigin.size() - 1);
    const size_t separator = dimensions.find(',');
    if (separator == std::string_view::npos || dimensions.find(',', separator + 1) != std::string_view::npos) {
        return std::nullopt;
    }

    const auto width = parse_positive_int(dimensions.substr(0, separator));
    const auto height = parse_positive_int(dimensions.substr(separator + 1));
    if (!width || !height) {
        return std::nullopt;
    }
    return cv::Size(*width, *height);
}
}

MAA_CTRL_UNIT_NS_BEGIN

HdcDeviceInfo::HdcDeviceInfo(const HdcConnection& connection)
    : connection_(connection)
    , files_(connection)
{
}

void HdcDeviceInfo::cleanup_temp_files()
{
    files_.cleanup();
}

void HdcDeviceInfo::reset()
{
    {
        std::lock_guard lock(mutex_);
        physical_size_.reset();
    }
    cleanup_temp_files();
}

std::optional<cv::Size> HdcDeviceInfo::physical_size() const
{
    std::lock_guard lock(mutex_);
    return physical_size_;
}

std::optional<cv::Size> HdcDeviceInfo::refresh_physical_size()
{
    auto file = files_.make_temp_file(".json");
    if (!file) {
        return std::nullopt;
    }

    std::string output;
    const bool command_ok = connection_.run_shell("uitest dumpLayout -p " + hdc_output::shell_quote(file->device_path), 20s, output);
    const bool saved =
        command_ok && !hdc_output::has_failure_marker(output) && hdc_output::lowercase(output).find("saved to:") != std::string::npos;
    if (!saved) {
        LogWarn << "uitest dumpLayout did not save a layout" << VAR(command_ok) << VAR(output);
        files_.remove(*file);
        return std::nullopt;
    }

    std::vector<uint8_t> bytes;
    if (!files_.recv(*file, bytes)) {
        return std::nullopt;
    }

    const std::string content(bytes.begin(), bytes.end());
    const auto size = parse_layout_bounds(content);
    if (!size) {
        LogWarn << "failed to parse the dumpLayout root bounds";
        return std::nullopt;
    }

    {
        std::lock_guard lock(mutex_);
        physical_size_ = *size;
    }
    LogInfo << "HarmonyOS physical size refreshed" << VAR(size->width) << VAR(size->height);
    return size;
}

std::optional<cv::Size> HdcDeviceInfo::parse_layout_bounds(std::string_view content)
{
    if (const auto direct_bounds = parse_bounds(content)) {
        return direct_bounds;
    }

    const auto layout = json::parse(content);
    if (!layout || !layout->is_object()) {
        return std::nullopt;
    }

    const std::string bounds = layout->get("attributes", "bounds", std::string { });
    return parse_bounds(bounds);
}

MAA_CTRL_UNIT_NS_END
