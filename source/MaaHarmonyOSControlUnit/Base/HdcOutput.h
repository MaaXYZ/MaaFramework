#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

inline bool looks_like_help(std::string_view output)
{
    const std::string lower = lowercase(output);
    constexpr std::array<std::string_view, 4> markers = { "usage", "help", "options:", "command line" };
    return std::ranges::any_of(markers, [&](std::string_view marker) { return lower.find(marker) != std::string::npos; });
}

inline bool has_unavailable_target_status(std::string_view status_text)
{
    size_t pos = 0;
    while (pos < status_text.size()) {
        while (pos < status_text.size() && std::isspace(static_cast<unsigned char>(status_text[pos])) != 0) {
            ++pos;
        }
        const size_t start = pos;
        while (pos < status_text.size() && std::isspace(static_cast<unsigned char>(status_text[pos])) == 0) {
            ++pos;
        }
        if (pos > start) {
            const std::string token = lowercase(status_text.substr(start, pos - start));
            if (token == "unauthorized" || token == "offline") {
                return true;
            }
        }
    }
    return false;
}

// Parses `hdc list targets` output, rejecting error/help text while filtering
// out per-device Unauthorized/Offline lines without failing healthy peers.
inline bool parse_target_list(std::string_view output, std::vector<std::string>& targets)
{
    if (looks_like_help(output)) {
        return false;
    }

    std::vector<std::string> parsed;
    size_t begin = 0;
    while (begin <= output.size()) {
        const size_t end = output.find('\n', begin);
        const std::string line = trim(output.substr(begin, end == std::string_view::npos ? end : end - begin));
        begin = end == std::string_view::npos ? output.size() + 1 : end + 1;
        if (line.empty() || line == "[Empty]") {
            continue;
        }
        if (line.front() == '[') {
            if (has_failure_marker(line)) {
                return false;
            }
            continue;
        }

        const size_t separator = line.find_first_of(" \t");
        std::string serial = line.substr(0, separator);
        const std::string rest = separator == std::string::npos ? std::string { } : trim(std::string_view(line).substr(separator));
        if (serial.empty() || has_failure_marker(serial)) {
            return false;
        }
        if (has_unavailable_target_status(rest)) {
            continue;
        }
        if (has_failure_marker(line)) {
            return false;
        }
        parsed.emplace_back(std::move(serial));
    }

    targets = std::move(parsed);
    return true;
}

inline std::optional<std::string> parse_model_output(std::string_view output)
{
    const std::string model = trim(output);
    if (model.empty() || model.find_first_of("\r\n") != std::string::npos) {
        return std::nullopt;
    }
    if (has_failure_marker(model) || looks_like_help(model)) {
        return std::nullopt;
    }
    return model;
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

inline constexpr std::string_view kInlineScreencapBegin = "__MAA_CAP_BEGIN__\n";
inline constexpr std::string_view kInlineScreencapEnd = "__MAA_CAP_END__\n";

inline bool has_screencap_saved_line(std::string_view output)
{
    return lowercase(output).find("saved to") != std::string::npos;
}

inline bool is_png_payload(std::string_view payload)
{
    // A complete PNG needs at least the 8-byte signature and the 12-byte IEND
    // chunk; real captures are much larger, and this rejects truncated frames.
    if (payload.size() < 24) {
        return false;
    }
    constexpr std::array<unsigned char, 8> kSignature = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
    constexpr std::array<unsigned char, 12> kIend = { 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82 };
    for (size_t index = 0; index < kSignature.size(); ++index) {
        if (static_cast<unsigned char>(payload[index]) != kSignature[index]) {
            return false;
        }
    }
    const size_t tail = payload.size() - kIend.size();
    for (size_t index = 0; index < kIend.size(); ++index) {
        if (static_cast<unsigned char>(payload[tail + index]) != kIend[index]) {
            return false;
        }
    }
    return true;
}

struct InlineJpegExtractResult
{
    std::string_view jpeg;
    bool snapshot_reported_failure = false;
    bool device_removed = false;
};

struct InlinePngExtractResult
{
    std::string_view png;
    bool screencap_reported_failure = false;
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

// Parses the single-command ScreenCap output. Like the snapshot path, the
// `; rm -f` suffix makes the shell exit code useless, so success is decided
// from the successful ScreenCap line, the binary framing, and the trailing
// removal output.
inline InlinePngExtractResult extract_inline_png(std::string_view raw)
{
    InlinePngExtractResult result;

    const auto begin_pos = raw.find(kInlineScreencapBegin);
    const auto end_pos = raw.rfind(kInlineScreencapEnd);
    const bool framed =
        begin_pos != std::string_view::npos && end_pos != std::string_view::npos && begin_pos + kInlineScreencapBegin.size() <= end_pos;
    if (!framed) {
        result.screencap_reported_failure = !has_screencap_saved_line(raw) && has_failure_marker(raw);
        return result;
    }

    const auto prefix = raw.substr(0, begin_pos);
    if (!screencap_ok(prefix)) {
        result.screencap_reported_failure = true;
        return result;
    }

    const auto payload_begin = begin_pos + kInlineScreencapBegin.size();
    const auto payload = raw.substr(payload_begin, end_pos - payload_begin);
    if (!is_png_payload(payload)) {
        return result;
    }

    result.png = payload;
    result.device_removed = !has_failure_marker(raw.substr(end_pos + kInlineScreencapEnd.size()));
    return result;
}

// Keeps high-volume binary payloads out of the logs. The control unit streams
// JPEG bytes through stdout, so both the generic subprocess log and the
// screencap failure logs must never print the raw buffer.
inline std::string summarize_for_log(std::string_view text, size_t max_prefix = 512)
{
    const std::string omitted = " <binary/omitted total=" + std::to_string(text.size()) + " bytes>";

    const auto snapshot_sentinel = text.find(kInlineSnapshotBegin);
    const auto screencap_sentinel = text.find(kInlineScreencapBegin);
    const auto sentinel = std::min(snapshot_sentinel, screencap_sentinel);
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

inline bool is_tcp_target(std::string_view serial)
{
    if (serial.empty() || serial.front() == '-') {
        return false;
    }
    for (char ch : serial) {
        const auto byte = static_cast<unsigned char>(ch);
        if (std::isspace(byte) != 0 || byte < 0x20 || byte == 0x7F || ch == '\'' || ch == '"') {
            return false;
        }
    }

    const auto colon = serial.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= serial.size()) {
        return false;
    }
    const auto port_text = serial.substr(colon + 1);
    int port = 0;
    for (char ch : port_text) {
        if (std::isdigit(static_cast<unsigned char>(ch)) == 0) {
            return false;
        }
        port = port * 10 + (ch - '0');
        if (port > 65535) {
            return false;
        }
    }
    if (port <= 0) {
        return false;
    }

    const auto host = serial.substr(0, colon);
    if (host.front() == '[') {
        if (host.back() != ']' || host.size() < 3) {
            return false;
        }
        const auto inner = host.substr(1, host.size() - 2);
        if (inner.find(':') == std::string_view::npos) {
            return false;
        }
        return std::ranges::all_of(inner, [](unsigned char ch) { return std::isxdigit(ch) != 0 || ch == ':' || ch == '.'; });
    }
    if (host.find(':') != std::string_view::npos) {
        return false;
    }
    return std::ranges::all_of(host, [](unsigned char ch) { return std::isalnum(ch) != 0 || ch == '.' || ch == '_' || ch == '-'; });
}

inline bool tconn_ok(std::string_view output)
{
    if (has_failure_marker(output)) {
        return false;
    }
    const std::string lower = lowercase(output);
    return lower.find("connect ok") != std::string::npos || lower.find("target is connected") != std::string::npos;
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
