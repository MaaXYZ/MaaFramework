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
    constexpr std::array<std::string_view, 12> markers = {
        "fail",      "error",   "cannot",       "offline", "invalid",       "missing parameter",
        "not found", "refused", "unsuccessful", "denied",  "not permitted", "read-only",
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

// Inline snapshot framing: each sentinel owns a trailing '\n' so that any
// text-mode newline conversion on the host/PTY path (0x0A -> 0x0D 0x0A) fails
// the match deterministically on the very first frame instead of silently
// corrupting an occasional payload. Both markers are emitted with the shell
// builtin `echo` because HarmonyOS ships `printf` as an external binary, and
// spawning it twice costs ~50 ms per frame.
inline constexpr std::string_view kInlineSnapshotBegin = "__MAA_SNAP_BEGIN__\n";
inline constexpr std::string_view kInlineSnapshotEnd = "__MAA_SNAP_END__\n";

inline bool has_snapshot_success_line(std::string_view output)
{
    return lowercase(output).find("success: snapshot display") != std::string::npos;
}

inline bool is_jpeg_payload(std::string_view payload)
{
    if (payload.size() < 4) {
        return false;
    }
    const auto byte_at = [payload](size_t index) {
        return static_cast<unsigned char>(payload[index]);
    };
    return byte_at(0) == 0xFF && byte_at(1) == 0xD8 && byte_at(payload.size() - 2) == 0xFF && byte_at(payload.size() - 1) == 0xD9;
}

struct InlineJpegExtractResult
{
    std::string_view jpeg;
    bool snapshot_reported_failure = false;
    bool device_removed = false;
};

// Parses the single-command snapshot output. The `; rm -f` suffix makes the
// shell exit code useless, so success is decided purely from the framing and
// the trailing removal output.
inline InlineJpegExtractResult extract_inline_jpeg(std::string_view raw)
{
    InlineJpegExtractResult result;

    const auto begin_pos = raw.find(kInlineSnapshotBegin);
    const auto end_pos = raw.rfind(kInlineSnapshotEnd);
    const bool framed =
        begin_pos != std::string_view::npos && end_pos != std::string_view::npos && begin_pos + kInlineSnapshotBegin.size() <= end_pos;
    if (!framed) {
        // Distinguish a failing snapshot_display from a broken inline pipe: the
        // former means the device tool itself is unavailable, so retrying the
        // same capture through file recv would only waste another ~500 ms.
        result.snapshot_reported_failure = !has_snapshot_success_line(raw) && has_failure_marker(raw);
        return result;
    }

    const auto prefix = raw.substr(0, begin_pos);
    if (!snapshot_ok(prefix)) {
        // The tool printed something other than a successful snapshot before the
        // sentinel: treat it as a device-side failure rather than a pipe fault.
        result.snapshot_reported_failure = true;
        return result;
    }

    const auto payload_begin = begin_pos + kInlineSnapshotBegin.size();
    const auto payload = raw.substr(payload_begin, end_pos - payload_begin);
    if (!is_jpeg_payload(payload)) {
        return result;
    }

    result.jpeg = payload;
    result.device_removed = !has_failure_marker(raw.substr(end_pos + kInlineSnapshotEnd.size()));
    return result;
}

// Keeps high-volume binary payloads out of the logs. The control unit streams
// JPEG bytes through stdout, so both the generic subprocess log and the
// screencap failure logs must never print the raw buffer.
inline std::string summarize_for_log(std::string_view text, size_t max_prefix = 512)
{
    const std::string omitted = " <binary/omitted total=" + std::to_string(text.size()) + " bytes>";

    const auto sentinel = text.find(kInlineSnapshotBegin);
    if (sentinel != std::string_view::npos) {
        return std::string(text.substr(0, std::min(sentinel, max_prefix))) + omitted;
    }

    const auto binary = std::ranges::find_if(text, [](char ch) {
        const auto byte = static_cast<unsigned char>(ch);
        const bool printable_control = ch == '\r' || ch == '\n' || ch == '\t';
        return (!printable_control && byte < 0x20) || byte == 0x7F;
    });
    if (binary == text.end()) {
        return std::string(text);
    }

    const auto prefix_size = std::min(static_cast<size_t>(binary - text.begin()), max_prefix);
    return std::string(text.substr(0, prefix_size)) + omitted;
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
