#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <string_view>

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace hdc_output
{

inline std::string trim(std::string_view text)
{
    const auto is_space = [](unsigned char ch) {
        return std::isspace(ch) != 0;
    };
    const auto begin = std::ranges::find_if_not(text, is_space);
    const auto end = std::find_if_not(text.rbegin(), text.rend(), is_space).base();
    if (begin >= end) {
        return { };
    }
    return std::string(begin, end);
}

inline std::string lowercase(std::string_view text)
{
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return result;
}

inline bool has_exact_line(std::string_view output, std::string_view expected)
{
    size_t begin = 0;
    while (begin <= output.size()) {
        const size_t end = output.find('\n', begin);
        const auto line = output.substr(begin, end == std::string_view::npos ? end : end - begin);
        if (lowercase(trim(line)) == expected) {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        begin = end + 1;
    }
    return false;
}

inline bool has_line_prefix(std::string_view output, std::string_view prefix)
{
    size_t begin = 0;
    while (begin <= output.size()) {
        const size_t end = output.find('\n', begin);
        const auto line = lowercase(trim(output.substr(begin, end == std::string_view::npos ? end : end - begin)));
        if (line.starts_with(prefix)) {
            return true;
        }
        if (end == std::string_view::npos) {
            break;
        }
        begin = end + 1;
    }
    return false;
}

inline bool has_failure_marker(std::string_view output)
{
    std::string lower = lowercase(output);
    // "No Error" is the successful uitest result, not an error marker.
    for (size_t pos = lower.find("no error"); pos != std::string::npos; pos = lower.find("no error", pos)) {
        lower.erase(pos, std::string_view("no error").size());
    }
    constexpr std::array<std::string_view, 9> markers = {
        "fail", "error", "cannot", "offline", "invalid", "missing parameter", "not found", "refused", "unsuccessful",
    };
    return std::ranges::any_of(markers, [&](std::string_view marker) { return lower.find(marker) != std::string::npos; });
}

inline bool input_ok(std::string_view output)
{
    const std::string stripped = trim(output);
    return !has_failure_marker(stripped) && (stripped.empty() || lowercase(stripped) == "no error");
}

inline bool snapshot_ok(std::string_view output)
{
    const std::string lower = lowercase(output);
    return !has_failure_marker(lower) && has_line_prefix(lower, "success: snapshot display") && lower.find("width:") != std::string::npos
           && lower.find("height:") != std::string::npos;
}

inline bool screencap_ok(std::string_view output)
{
    return !has_failure_marker(output) && lowercase(output).find("saved to") != std::string::npos;
}

inline bool transfer_ok(std::string_view output)
{
    return !has_failure_marker(output);
}

inline bool aa_start_ok(std::string_view output)
{
    return !has_failure_marker(output) && has_exact_line(output, "start ability successfully.");
}

inline bool aa_stop_ok(std::string_view output)
{
    return !has_failure_marker(output) && has_exact_line(output, "force stop process successfully.");
}

inline std::string shell_quote(std::string_view text)
{
    std::string quoted = "'";
    for (char ch : text) {
        if (ch == '\'') {
            quoted += "'\\''";
        }
        else {
            quoted += ch;
        }
    }
    quoted += '\'';
    return quoted;
}

inline int swipe_duration_to_velocity(int x1, int y1, int x2, int y2, int duration)
{
    constexpr int kMinVelocity = 200;
    constexpr int kMaxVelocity = 40000;
    const int safe_duration = std::max(duration, 1);
    const double distance = std::hypot(static_cast<double>(x2) - x1, static_cast<double>(y2) - y1);
    const double velocity = distance * 1000.0 / safe_duration;
    if (velocity >= kMaxVelocity) {
        return kMaxVelocity;
    }
    return std::clamp(static_cast<int>(std::lround(velocity)), kMinVelocity, kMaxVelocity);
}

} // namespace hdc_output

MAA_CTRL_UNIT_NS_END
