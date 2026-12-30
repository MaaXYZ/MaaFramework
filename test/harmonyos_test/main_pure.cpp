#include <limits>
#include <string>

#include "Base/HdcOutput.h"
#include "Input/HarmonyOSKeyMap.h"
#include "Screencap/HdcSizePolicy.h"
#include "TestUtils.h"

namespace
{

using namespace MAA_CTRL_UNIT_NS;

void test_output_markers()
{
    using namespace hdc_output;

    HARMONYOS_CHECK(trim(" \tCHZ-AL00 \r\n") == "CHZ-AL00");
    HARMONYOS_CHECK(trim(" \r\n\t").empty());

    HARMONYOS_CHECK(has_failure_marker("[Fail]Error opening file"));
    HARMONYOS_CHECK(has_failure_marker("error: failed to start ability.\nError Code: 1"));
    HARMONYOS_CHECK(has_failure_marker("device offline"));
    HARMONYOS_CHECK(has_failure_marker("fail"));
    HARMONYOS_CHECK(has_failure_marker("failure"));
    HARMONYOS_CHECK(has_failure_marker("unsuccessful"));
    HARMONYOS_CHECK(!has_failure_marker("No Error"));

    HARMONYOS_CHECK(input_ok(""));
    HARMONYOS_CHECK(input_ok(" \r\n"));
    HARMONYOS_CHECK(input_ok("No Error"));
    HARMONYOS_CHECK(!input_ok("Missing parameter"));
    HARMONYOS_CHECK(!input_ok("Invalid click"));
    HARMONYOS_CHECK(!input_ok("unexpected output"));
    HARMONYOS_CHECK(!input_ok("No Error followed by unexpected output"));

    HARMONYOS_CHECK(snapshot_ok("success: snapshot display 0 width: 1128, height: 2444"));
    HARMONYOS_CHECK(!snapshot_ok("success without dimensions"));
    HARMONYOS_CHECK(!snapshot_ok("[Fail] success width: 1 height: 1"));
    HARMONYOS_CHECK(!snapshot_ok("unsuccessful width: 1 height: 1"));
    HARMONYOS_CHECK(!snapshot_ok("success width: 1 height: 1"));

    HARMONYOS_CHECK(screencap_ok("ScreenCap saved to /data/local/tmp/a.png"));
    HARMONYOS_CHECK(screencap_ok("DumpLayout saved to:/data/local/tmp/a.json"));
    HARMONYOS_CHECK(!screencap_ok("[Fail] ScreenCap saved to nowhere"));

    HARMONYOS_CHECK(transfer_ok("File transfer finished"));
    HARMONYOS_CHECK(transfer_ok(""));
    HARMONYOS_CHECK(!transfer_ok("[Fail]Error opening file"));

    HARMONYOS_CHECK(aa_start_ok("start ability successfully."));
    HARMONYOS_CHECK(!aa_start_ok("error: failed to start ability."));
    HARMONYOS_CHECK(!aa_start_ok(""));
    HARMONYOS_CHECK(!aa_start_ok("start ability unsuccessfully"));
    HARMONYOS_CHECK(aa_start_ok("log line\nstart ability successfully.\n"));
    HARMONYOS_CHECK(aa_stop_ok("force stop process successfully."));
    HARMONYOS_CHECK(!aa_stop_ok(""));
    HARMONYOS_CHECK(!aa_stop_ok("usage: aa force-stop"));
    HARMONYOS_CHECK(!aa_stop_ok("unknown command"));
    HARMONYOS_CHECK(!aa_stop_ok("Error Code: 1"));
}

void test_quoting_and_velocity()
{
    using namespace hdc_output;

    HARMONYOS_CHECK(shell_quote("") == "''");
    HARMONYOS_CHECK(shell_quote("plain") == "'plain'");
    HARMONYOS_CHECK(shell_quote("a b") == "'a b'");
    HARMONYOS_CHECK(shell_quote("a'b") == "'a'\\''b'");
    HARMONYOS_CHECK(shell_quote("中文") == "'中文'");
    HARMONYOS_CHECK(shell_quote("$HOME `id`") == "'$HOME `id`'");

    HARMONYOS_CHECK(swipe_duration_to_velocity(0, 0, 100, 0, 100) == 1000);
    HARMONYOS_CHECK(swipe_duration_to_velocity(0, 0, 0, 0, 100) == 200);
    HARMONYOS_CHECK(swipe_duration_to_velocity(0, 0, 3, 4, 1000) == 200);
    HARMONYOS_CHECK(swipe_duration_to_velocity(0, 0, 100, 0, 0) == 40000);
    HARMONYOS_CHECK(swipe_duration_to_velocity(0, 0, 100, 0, -1) == 40000);
    HARMONYOS_CHECK(
        swipe_duration_to_velocity(
            std::numeric_limits<int>::min(),
            std::numeric_limits<int>::min(),
            std::numeric_limits<int>::max(),
            std::numeric_limits<int>::max(),
            1)
        == 40000);
}

void test_key_mapping()
{
    HARMONYOS_CHECK(android_to_harmonyos_keycode(3) == 1);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(4) == 2);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(7) == 2000);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(29) == 2017);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(187) == 2717);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(219) == 2722);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(0) == -1);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(999) == -1);
    HARMONYOS_CHECK(android_to_harmonyos_keycode(-1) == -1);
}

void test_size_policy()
{
    // Smart-resolution scaling: 720x1560 is exactly 1128x2444 / 1.5666... ratio.
    HARMONYOS_CHECK(!aspect_ratio_mismatched(720, 1560, 1128, 2444));
    // 1-2 px rounding differences must stay inside the 5% tolerance.
    HARMONYOS_CHECK(!aspect_ratio_mismatched(721, 1560, 1128, 2444));
    HARMONYOS_CHECK(!aspect_ratio_mismatched(719, 1559, 1128, 2444));
    // Exactly 5% deviation is tolerated; just above it is a mismatch.
    HARMONYOS_CHECK(!aspect_ratio_mismatched(19, 10, 20, 10));
    HARMONYOS_CHECK(aspect_ratio_mismatched(18, 10, 20, 10));
    // Foldable unfold (1080x2400 -> 1800x2000) and near-square unfold.
    HARMONYOS_CHECK(aspect_ratio_mismatched(1080, 2400, 1800, 2000));
    HARMONYOS_CHECK(aspect_ratio_mismatched(1080, 2400, 2240, 2240));
    // Invalid dimensions fail closed.
    HARMONYOS_CHECK(aspect_ratio_mismatched(0, 10, 20, 40));
    HARMONYOS_CHECK(aspect_ratio_mismatched(-1, 10, 20, 40));
    HARMONYOS_CHECK(aspect_ratio_mismatched(10, 20, 0, 40));

    HARMONYOS_CHECK(orientation_flipped(10, 20, 30, 10));
    HARMONYOS_CHECK(!orientation_flipped(10, 20, 20, 40));
    HARMONYOS_CHECK(!orientation_flipped(20, 20, 10, 10));

    // gap(n) = min(2^(n-1) - 1, 31).
    HARMONYOS_CHECK(size_refresh_gap_frames(0) == 0);
    HARMONYOS_CHECK(size_refresh_gap_frames(1) == 0);
    HARMONYOS_CHECK(size_refresh_gap_frames(2) == 1);
    HARMONYOS_CHECK(size_refresh_gap_frames(3) == 3);
    HARMONYOS_CHECK(size_refresh_gap_frames(4) == 7);
    HARMONYOS_CHECK(size_refresh_gap_frames(5) == 15);
    HARMONYOS_CHECK(size_refresh_gap_frames(6) == 31);
    HARMONYOS_CHECK(size_refresh_gap_frames(7) == 31);
    HARMONYOS_CHECK(size_refresh_gap_frames(100) == 31);
}

std::string synthetic_jpeg()
{
    return std::string("\xFF\xD8\x01\x02\xFF\xD9", 6);
}

std::string synthetic_png()
{
    std::string png("\x89PNG\r\n\x1A\n", 8);
    png += "data";
    png += std::string("\x00\x00\x00\x00IEND\xAE\x42\x60\x82", 12);
    return png;
}

std::string frame_inline(const std::string& prefix, const std::string& payload, const std::string& suffix)
{
    return prefix + std::string(hdc_output::kInlineSnapshotBegin) + payload + std::string(hdc_output::kInlineSnapshotEnd) + suffix;
}

std::string frame_inline_png(const std::string& prefix, const std::string& payload, const std::string& suffix)
{
    return prefix + std::string(hdc_output::kInlineScreencapBegin) + payload + std::string(hdc_output::kInlineScreencapEnd) + suffix;
}

void test_inline_snapshot_extract()
{
    using namespace hdc_output;

    const std::string success =
        "fileType: \nprocess: display 0, file type: jpeg, width: 1128, height: 2444\n\nsuccess: snapshot display 0 , ";
    const std::string jpeg = synthetic_jpeg();
    HARMONYOS_CHECK(is_jpeg_payload(jpeg));
    HARMONYOS_CHECK(!is_jpeg_payload(""));
    HARMONYOS_CHECK(!is_jpeg_payload("\xFF\xD8\xFF"));
    HARMONYOS_CHECK(!is_jpeg_payload("\xFF\xD8\x01\x02\xFF\xD8"));

    // extract_inline_jpeg() returns a view over the caller's buffer, so every
    // frame must outlive the result; keep it in a named string.
    // Clean frame: payload extracted, device-side `; rm -f` confirmed silent.
    {
        const std::string frame = frame_inline(success, jpeg, "");
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg == jpeg);
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
        HARMONYOS_CHECK(result.device_removed);
    }
    // Failed `; rm -f`: the frame is still valid but the slot stays dirty.
    {
        const std::string frame = frame_inline(success, jpeg, "[Fail]Error removing file\n");
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg == jpeg);
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
        HARMONYOS_CHECK(!result.device_removed);
    }
    // Missing begin sentinel: transport-level failure, not a tool verdict.
    {
        const std::string raw = success + jpeg + std::string(kInlineSnapshotEnd);
        const auto result = extract_inline_jpeg(raw);
        HARMONYOS_CHECK(result.jpeg.empty());
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
    }
    // Missing end sentinel: truncated capture.
    {
        const std::string raw = success + std::string(kInlineSnapshotBegin) + jpeg;
        const auto result = extract_inline_jpeg(raw);
        HARMONYOS_CHECK(result.jpeg.empty());
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
    }
    // CRLF conversion on the sentinel: the newline canary must fail.
    {
        const std::string raw = success + "__MAA_SNAP_BEGIN__\r\n" + jpeg + std::string(kInlineSnapshotEnd);
        const auto result = extract_inline_jpeg(raw);
        HARMONYOS_CHECK(result.jpeg.empty());
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
    }
    // Device-side snapshot failure: skip the redundant file-recv retry.
    {
        const std::string frame = "[Fail]snapshot unavailable\n[Fail]Error removing file\n";
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg.empty());
        HARMONYOS_CHECK(result.snapshot_reported_failure);
    }
    // Success line but broken framing: must trigger the file-recv fallback.
    {
        const std::string frame = success + "sh: printf: not found\n";
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg.empty());
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
    }
    // Truncated payload without EOI.
    {
        const std::string frame = frame_inline(success, std::string("\xFF\xD8\x01\x02", 4), "");
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg.empty());
        HARMONYOS_CHECK(!result.snapshot_reported_failure);
    }
    // Trailing whitespace after the JPEG must fail the exact EOI check.
    {
        const std::string spaced = frame_inline(success, jpeg + " ", "");
        const auto result = extract_inline_jpeg(spaced);
        HARMONYOS_CHECK(result.jpeg.empty());
        const std::string crlf_frame = frame_inline(success, jpeg + "\r", "");
        const auto crlf = extract_inline_jpeg(crlf_frame);
        HARMONYOS_CHECK(crlf.jpeg.empty());
    }
    // Non-JPEG header.
    {
        const std::string frame = frame_inline(success, std::string("\x89PNG\xFF\xD9", 6), "");
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg.empty());
    }
    // Payload that is merely too short.
    {
        const std::string frame = frame_inline(success, "\xFF\xD8", "");
        const auto result = extract_inline_jpeg(frame);
        HARMONYOS_CHECK(result.jpeg.empty());
    }
}

void test_summarize_for_log()
{
    using namespace hdc_output;

    HARMONYOS_CHECK(
        summarize_for_log("success: snapshot display 0 width: 1, height: 2\n") == "success: snapshot display 0 width: 1, height: 2\n");
    HARMONYOS_CHECK(summarize_for_log("line1\r\nline2\ttail") == "line1\r\nline2\ttail");

    // High-volume binary payloads are reduced to a readable prefix plus a size.
    const std::string inline_output = frame_inline("success: snapshot display 0 width: 1, height: 1\n", synthetic_jpeg(), "");
    const std::string summarized = summarize_for_log(inline_output);
    HARMONYOS_CHECK(summarized.starts_with("success: snapshot display 0 width: 1, height: 1\n"));
    HARMONYOS_CHECK(summarized.ends_with(" <binary/omitted total=" + std::to_string(inline_output.size()) + " bytes>"));
    HARMONYOS_CHECK(summarized.find(std::string(kInlineSnapshotBegin)) == std::string::npos);
    HARMONYOS_CHECK(summarized.find(std::string("\xFF\xD8", 2)) == std::string::npos);

    // A NUL byte is enough to treat the rest as binary; the readable prefix stays.
    const std::string with_nul("hello\0world", 11);
    const std::string nul_summary = summarize_for_log(std::string_view(with_nul.data(), with_nul.size()));
    HARMONYOS_CHECK(nul_summary.starts_with("hello"));
    HARMONYOS_CHECK(nul_summary.ends_with(" <binary/omitted total=11 bytes>"));
    HARMONYOS_CHECK(nul_summary.find("world") == std::string::npos);

    // The readable prefix is capped by max_prefix.
    const std::string long_text = std::string(100, 'a') + std::string(1, '\0') + "tail";
    const std::string capped = summarize_for_log(long_text, 10);
    HARMONYOS_CHECK(capped.starts_with("aaaaaaaaaa <binary/omitted"));

    const std::string inline_png = frame_inline_png("ScreenCap saved to /data/local/tmp/a.png\n", synthetic_png(), "");
    const std::string summarized_png = summarize_for_log(inline_png);
    HARMONYOS_CHECK(summarized_png.starts_with("ScreenCap saved to /data/local/tmp/a.png\n"));
    HARMONYOS_CHECK(summarized_png.ends_with(" <binary/omitted total=" + std::to_string(inline_png.size()) + " bytes>"));
    HARMONYOS_CHECK(summarized_png.find(std::string(kInlineScreencapBegin)) == std::string::npos);
    HARMONYOS_CHECK(summarized_png.find("\x89PNG", 4) == std::string::npos);
}

void test_inline_screencap_extract()
{
    using namespace hdc_output;

    const std::string success = "ScreenCap saved to /data/local/tmp/frame.png\n";
    const std::string png = synthetic_png();
    HARMONYOS_CHECK(is_png_payload(png));
    HARMONYOS_CHECK(!is_png_payload(""));
    HARMONYOS_CHECK(!is_png_payload(std::string("\x89PNG\r\n\x1A\n", 8)));
    HARMONYOS_CHECK(!is_png_payload(std::string(png.begin(), png.end() - 1)));
    HARMONYOS_CHECK(!is_png_payload(std::string(png).replace(1, 1, "X")));
    HARMONYOS_CHECK(!is_png_payload(std::string(png).replace(png.size() - 1, 1, "X")));
    HARMONYOS_CHECK(!is_png_payload(png + " "));

    {
        const std::string frame = frame_inline_png(success, png, "");
        const auto result = extract_inline_png(frame);
        HARMONYOS_CHECK(result.png == png);
        HARMONYOS_CHECK(!result.screencap_reported_failure);
        HARMONYOS_CHECK(result.device_removed);
    }
    {
        const std::string frame = frame_inline_png(success, png, "[Fail]Error removing file\n");
        const auto result = extract_inline_png(frame);
        HARMONYOS_CHECK(result.png == png);
        HARMONYOS_CHECK(!result.screencap_reported_failure);
        HARMONYOS_CHECK(!result.device_removed);
    }
    {
        const std::string raw = success + png + std::string(kInlineScreencapEnd);
        const auto result = extract_inline_png(raw);
        HARMONYOS_CHECK(result.png.empty());
        HARMONYOS_CHECK(!result.screencap_reported_failure);
    }
    {
        const std::string raw = success + std::string(kInlineScreencapBegin) + png;
        const auto result = extract_inline_png(raw);
        HARMONYOS_CHECK(result.png.empty());
        HARMONYOS_CHECK(!result.screencap_reported_failure);
    }
    {
        const std::string raw = success + "__MAA_CAP_BEGIN__\r\n" + png + std::string(kInlineScreencapEnd);
        const auto result = extract_inline_png(raw);
        HARMONYOS_CHECK(result.png.empty());
        HARMONYOS_CHECK(!result.screencap_reported_failure);
    }
    {
        const std::string frame = "[Fail]ScreenCap error\n[Fail]Error removing file\n";
        const auto result = extract_inline_png(frame);
        HARMONYOS_CHECK(result.png.empty());
        HARMONYOS_CHECK(result.screencap_reported_failure);
    }
    {
        const std::string frame = success + "sh: cat: not found\n";
        const auto result = extract_inline_png(frame);
        HARMONYOS_CHECK(result.png.empty());
        HARMONYOS_CHECK(!result.screencap_reported_failure);
    }
    {
        const std::string frame = frame_inline_png(success, std::string(png.begin(), png.end() - 2), "");
        const auto result = extract_inline_png(frame);
        HARMONYOS_CHECK(result.png.empty());
    }
    {
        const std::string frame = frame_inline_png(success, std::string("\xFF\xD8\x01\x02", 4), "");
        const auto result = extract_inline_png(frame);
        HARMONYOS_CHECK(result.png.empty());
    }
}

void test_tcp_target_and_tconn_output()
{
    using namespace hdc_output;

    HARMONYOS_CHECK(is_tcp_target("10.10.10.141:5555"));
    HARMONYOS_CHECK(is_tcp_target("127.0.0.1:5555"));
    HARMONYOS_CHECK(is_tcp_target("[::1]:5555"));
    HARMONYOS_CHECK(is_tcp_target("phone.local:5555"));
    HARMONYOS_CHECK(!is_tcp_target(""));
    HARMONYOS_CHECK(!is_tcp_target("CHZ-AL00"));
    HARMONYOS_CHECK(!is_tcp_target("emulator-5554"));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141:0"));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141:65536"));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141:99999"));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141:"));
    HARMONYOS_CHECK(!is_tcp_target(":5555"));
    HARMONYOS_CHECK(!is_tcp_target("-10.10.10.141:5555"));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141: 5555"));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141:5555 "));
    HARMONYOS_CHECK(!is_tcp_target("10.10.10.141:5555\n"));
    HARMONYOS_CHECK(!is_tcp_target("foo:bar:5555"));
    HARMONYOS_CHECK(!is_tcp_target("[::1:5555"));
    HARMONYOS_CHECK(!is_tcp_target("[abc]:5555"));
    HARMONYOS_CHECK(!is_tcp_target("host/../:5555"));

    HARMONYOS_CHECK(tconn_ok("Connect OK\n"));
    HARMONYOS_CHECK(tconn_ok("Target is connected\n"));
    HARMONYOS_CHECK(!tconn_ok(""));
    HARMONYOS_CHECK(!tconn_ok("[Fail]Connect failed\n"));
    HARMONYOS_CHECK(!tconn_ok("error: offline\n"));
    HARMONYOS_CHECK(!tconn_ok("Target is connected offline\n"));
}

void test_discovery_parsers()
{
    using namespace hdc_output;

    HARMONYOS_CHECK(looks_like_help("Usage: hdc [options] command\n"));
    HARMONYOS_CHECK(!looks_like_help("CHZ-AL00"));

    std::vector<std::string> targets;
    HARMONYOS_CHECK(parse_target_list("", targets) && targets.empty());
    HARMONYOS_CHECK(parse_target_list("[Empty]\n", targets) && targets.empty());
    HARMONYOS_CHECK(parse_target_list("fake-alpha\n\nfake-beta extra\n[Empty]\n", targets));
    HARMONYOS_CHECK(targets == std::vector<std::string>({ "fake-alpha", "fake-beta" }));

    // Unauthorized and offline devices are filtered line-by-line without losing
    // healthy devices in the same listing.
    HARMONYOS_CHECK(parse_target_list("ABC123 Unauthorized\nDEVICE123\nOFF999 Offline\nDEV456\tUSB\tConnected\tlocalhost\thdc\n", targets));
    HARMONYOS_CHECK(targets == std::vector<std::string>({ "DEVICE123", "DEV456" }));

    // Command-level errors and usage text fail the listing outright.
    HARMONYOS_CHECK(!parse_target_list("[Fail]Error listing targets\n", targets));
    HARMONYOS_CHECK(!parse_target_list("Permission denied\n", targets));
    HARMONYOS_CHECK(!parse_target_list("error: offline\n", targets));
    HARMONYOS_CHECK(!parse_target_list("Usage: hdc [options] command\n", targets));

    HARMONYOS_CHECK(parse_model_output("CHZ-AL00  \r\n") == std::optional<std::string>("CHZ-AL00"));
    HARMONYOS_CHECK(!parse_model_output(" \r\n "));
    HARMONYOS_CHECK(!parse_model_output("Permission denied\n"));
    HARMONYOS_CHECK(!parse_model_output("[Fail]model unavailable\n"));
    HARMONYOS_CHECK(!parse_model_output("Usage: param get <key>\n"));
    HARMONYOS_CHECK(!parse_model_output("line1\nline2\n"));
}

} // namespace

int main()
{
    test_output_markers();
    test_quoting_and_velocity();
    test_key_mapping();
    test_size_policy();
    test_inline_snapshot_extract();
    test_summarize_for_log();
    test_inline_screencap_extract();
    test_tcp_target_and_tconn_output();
    test_discovery_parsers();
    return harmonyos_test_failures == 0 ? 0 : 1;
}
