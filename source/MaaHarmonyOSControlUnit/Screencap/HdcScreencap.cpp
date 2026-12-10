// Derived in part from hmnextauto / hmdriver2, Copyright (c) 2024 matrixer, MIT License
#include "HdcScreencap.h"

#include <chrono>
#include <utility>
#include <vector>

#include "Base/HdcOutput.h"
#include "General/HdcConnection.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Screencap/HdcSizePolicy.h"

using namespace std::chrono_literals;

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
bool is_orientation_flipped(const cv::Size& lhs, const cv::Size& rhs)
{
    return orientation_flipped(lhs.width, lhs.height, rhs.width, rhs.height);
}

bool is_aspect_ratio_mismatched(const cv::Size& lhs, const cv::Size& rhs)
{
    return aspect_ratio_mismatched(lhs.width, lhs.height, rhs.width, rhs.height);
}
}

HdcScreencap::HdcScreencap(const HdcConnection& connection, HdcDeviceInfo& device_info, MaaHarmonyOSScreencapMethod methods)
    : connection_(connection)
    , device_info_(device_info)
    , methods_(methods)
    , files_(connection)
{
}

bool HdcScreencap::screencap(cv::Mat& image)
{
    if (!connection_.connected()) {
        LogError << "cannot capture HarmonyOS screen while disconnected";
        return false;
    }

    if ((methods_ & MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv) != 0) {
        if (capture_and_normalize(true, image)) {
            LogInfo << "HarmonyOS screencap captured with SnapshotDisplayAndRecv";
            return true;
        }
        if ((methods_ & MaaHarmonyOSScreencapMethod_ScreenCap) != 0) {
            LogWarn << "HarmonyOS SnapshotDisplayAndRecv capture failed; falling back to ScreenCap";
        }
    }

    if ((methods_ & MaaHarmonyOSScreencapMethod_ScreenCap) != 0) {
        if (capture_and_normalize(false, image)) {
            LogInfo << "HarmonyOS screencap captured with ScreenCap";
            return true;
        }
    }

    LogError << "all enabled HarmonyOS screencap methods failed" << VAR(methods_);
    return false;
}

void HdcScreencap::cleanup_temp_files()
{
    files_.cleanup();
}

void HdcScreencap::reset_session()
{
    cleanup_temp_files();
    device_info_.reset();

    std::lock_guard lock(mutex_);
    stable_raw_size_.reset();
    pending_same_aspect_raw_size_.reset();
    backoff_raw_size_.reset();
    refresh_failures_ = 0;
    frames_since_failure_ = 0;
}

bool HdcScreencap::capture_snapshot(cv::Mat& image)
{
    auto file = files_.make_temp_file(".jpeg");
    if (!file) {
        return false;
    }

    std::string output;
    const bool command_ok = connection_.run_shell("snapshot_display -f " + hdc_output::shell_quote(file->device_path), 20s, output);
    if (!command_ok || !hdc_output::snapshot_ok(output)) {
        LogWarn << "snapshot_display failed" << VAR(command_ok) << VAR(output);
        files_.remove(*file);
        return false;
    }
    return receive_and_decode(*file, image);
}

bool HdcScreencap::capture_screencap(cv::Mat& image)
{
    auto file = files_.make_temp_file(".png");
    if (!file) {
        return false;
    }

    std::string output;
    const bool command_ok = connection_.run_shell("uitest screenCap -p " + hdc_output::shell_quote(file->device_path), 20s, output);
    if (!command_ok || !hdc_output::screencap_ok(output)) {
        LogWarn << "uitest screenCap failed" << VAR(command_ok) << VAR(output);
        files_.remove(*file);
        return false;
    }
    return receive_and_decode(*file, image);
}

bool HdcScreencap::capture_and_normalize(bool snapshot, cv::Mat& image)
{
    cv::Mat captured;
    const bool captured_ok = snapshot ? capture_snapshot(captured) : capture_screencap(captured);
    if (!captured_ok) {
        return false;
    }

    refresh_physical_size_if_needed(captured.size());
    if (!normalize_physical_size(captured)) {
        return false;
    }

    image = std::move(captured);
    return true;
}

bool HdcScreencap::receive_and_decode(const HdcTempFile& file, cv::Mat& image)
{
    std::vector<uint8_t> content;
    if (!files_.recv(file, content)) {
        return false;
    }

    cv::Mat decoded;
    try {
        decoded = cv::imdecode(content, cv::IMREAD_COLOR);
    }
    catch (const cv::Exception& e) {
        LogError << "OpenCV threw while decoding the HarmonyOS screenshot" << VAR(file.host_path) << e.what();
        return false;
    }
    if (decoded.empty()) {
        LogError << "failed to decode the HarmonyOS screenshot" << VAR(file.host_path) << VAR(content.size());
        return false;
    }

    image = std::move(decoded);
    return true;
}

// Known boundary: a same-orientation, same-aspect-ratio resolution switch that
// happens after connect() but before the first captured frame is not refreshed
// on that first frame, because stable_raw_size_ is still empty and the aspect
// ratio already matches. This keeps the first frame free of an extra dumpLayout
// for smart-resolution devices; every change after the first frame is detected
// through stable_raw_size_.
void HdcScreencap::refresh_physical_size_if_needed(const cv::Size& image_size)
{
    const auto physical = device_info_.physical_size();
    bool needs_refresh = !physical || is_orientation_flipped(image_size, *physical) || is_aspect_ratio_mismatched(image_size, *physical);

    bool runtime_raw_changed = false;
    bool allowed = false;
    {
        std::lock_guard lock(mutex_);
        runtime_raw_changed = stable_raw_size_ && *stable_raw_size_ != image_size;
        if (!needs_refresh && runtime_raw_changed) {
            needs_refresh = true;
        }
        if (!needs_refresh) {
            stable_raw_size_ = image_size;
            pending_same_aspect_raw_size_.reset();
            backoff_raw_size_.reset();
            refresh_failures_ = 0;
            frames_since_failure_ = 0;
            return;
        }

        if (!backoff_raw_size_ || *backoff_raw_size_ != image_size) {
            backoff_raw_size_ = image_size;
            refresh_failures_ = 0;
            frames_since_failure_ = 0;
        }
        allowed = refresh_failures_ == 0 || frames_since_failure_ >= size_refresh_gap_frames(refresh_failures_);
        if (!allowed) {
            ++frames_since_failure_;
        }
    }
    if (!allowed) {
        return;
    }

    // dumpLayout is a blocking HDC round trip, so it must not run while the
    // state mutex is held: get_info() would stall behind it.
    const auto refreshed = device_info_.refresh_physical_size();

    std::lock_guard lock(mutex_);
    const bool aligned =
        refreshed && !is_orientation_flipped(image_size, *refreshed) && !is_aspect_ratio_mismatched(image_size, *refreshed);
    if (!aligned) {
        ++refresh_failures_;
        frames_since_failure_ = 0;
        // A failed query is not a verdict: drop the pending recheck so the next
        // successful old-bounds result is rechecked again instead of being
        // confirmed one frame too early (which would freeze the stale bounds).
        pending_same_aspect_raw_size_.reset();
        return;
    }

    // A running same-orientation/same-aspect raw-size change can outrun the
    // layout query: the first dumpLayout may still report the previous physical
    // bounds (one transition frame) or keep reporting them while smart
    // resolution is being enabled. Locking stable_raw_size_ here would freeze
    // the stale bounds forever, so withhold it for one frame and recheck. The
    // next frame either sees the new bounds or the same verdict, which confirms
    // a genuine smart-resolution toggle and costs no further dumpLayout.
    const bool stale_same_aspect = runtime_raw_changed && physical && *refreshed == *physical && *refreshed != image_size
                                   && pending_same_aspect_raw_size_ != image_size;
    if (stale_same_aspect) {
        pending_same_aspect_raw_size_ = image_size;
        backoff_raw_size_.reset();
        refresh_failures_ = 0;
        frames_since_failure_ = 0;
        LogWarn << "physical size still reports the previous same-aspect geometry; rechecking on the next frame" << VAR(image_size)
                << VAR(*refreshed);
        return;
    }

    stable_raw_size_ = image_size;
    pending_same_aspect_raw_size_.reset();
    backoff_raw_size_.reset();
    refresh_failures_ = 0;
    frames_since_failure_ = 0;
}

bool HdcScreencap::normalize_physical_size(cv::Mat& image)
{
    if (image.empty()) {
        return false;
    }

    auto physical_size = device_info_.physical_size();
    if (!physical_size) {
        LogWarn << "returning a screenshot without physical-size normalization; input coordinates may not match";
        return true;
    }

    const cv::Size image_size = image.size();
    if (is_orientation_flipped(image_size, *physical_size)) {
        LogWarn << "skipping screenshot resize because its orientation differs from the physical layout" << VAR(image_size.width)
                << VAR(image_size.height) << VAR(physical_size->width) << VAR(physical_size->height);
        return true;
    }
    if (is_aspect_ratio_mismatched(image_size, *physical_size)) {
        LogWarn << "skipping screenshot resize because its aspect ratio differs from the physical layout" << VAR(image_size.width)
                << VAR(image_size.height) << VAR(physical_size->width) << VAR(physical_size->height);
        return true;
    }

    if (image_size == *physical_size) {
        return true;
    }

    cv::Mat resized;
    try {
        cv::resize(image, resized, *physical_size, 0, 0, cv::INTER_LANCZOS4);
    }
    catch (const cv::Exception& e) {
        LogError << "OpenCV threw while resizing the HarmonyOS screenshot" << VAR(image_size) << VAR(*physical_size) << e.what();
        return false;
    }
    if (resized.empty()) {
        LogError << "failed to resize the HarmonyOS screenshot" << VAR(image_size) << VAR(*physical_size);
        return false;
    }

    image = std::move(resized);
    return true;
}

MAA_CTRL_UNIT_NS_END
