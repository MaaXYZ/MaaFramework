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

} // namespace

int main()
{
    test_output_markers();
    test_quoting_and_velocity();
    test_key_mapping();
    test_size_policy();
    return harmonyos_test_failures == 0 ? 0 : 1;
}
