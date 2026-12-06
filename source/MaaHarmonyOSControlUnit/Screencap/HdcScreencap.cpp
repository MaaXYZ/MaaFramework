// Derived in part from hmnextauto / hmdriver2, Copyright (c) 2024 matrixer, MIT License
#include "HdcScreencap.h"

#include <chrono>
#include <thread>
#include <utility>
#include <vector>

#include "Base/HdcOutput.h"
#include "General/HdcConnection.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/NoWarningCV.hpp"

using namespace std::chrono_literals;

namespace
{
bool opposite_orientation(const cv::Size& lhs, const cv::Size& rhs)
{
    return (lhs.width < lhs.height && rhs.width > rhs.height) || (lhs.width > lhs.height && rhs.width < rhs.height);
}
}

MAA_CTRL_UNIT_NS_BEGIN

HdcScreencap::HdcScreencap(const HdcConnection& connection, HdcDeviceInfo& device_info, MaaHarmonyOSScreencapMethod methods)
    : connection_(connection)
    , device_info_(device_info)
    , methods_(methods)
    , files_(connection)
{
}

bool HdcScreencap::screencap(cv::Mat& image)
{
    {
        std::lock_guard lock(mutex_);
        last_method_.clear();
    }

    if (!connection_.connected()) {
        LogError << "cannot capture HarmonyOS screen while disconnected";
        return false;
    }

    ensure_physical_size();

    cv::Mat captured;
    if ((methods_ & MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv) != 0 && capture_snapshot(captured)
        && normalize_physical_size(captured)) {
        image = std::move(captured);
        set_last_method("SnapshotDisplayAndRecv");
        return true;
    }

    captured.release();
    if ((methods_ & MaaHarmonyOSScreencapMethod_ScreenCap) != 0 && capture_screencap(captured) && normalize_physical_size(captured)) {
        image = std::move(captured);
        set_last_method("ScreenCap");
        return true;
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
    physical_size_retry_done_ = false;
    last_method_.clear();
}

std::string HdcScreencap::last_method() const
{
    std::lock_guard lock(mutex_);
    return last_method_;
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

void HdcScreencap::ensure_physical_size()
{
    if (device_info_.physical_size()) {
        return;
    }

    {
        std::lock_guard lock(mutex_);
        if (physical_size_retry_done_) {
            return;
        }
        physical_size_retry_done_ = true;
    }

    constexpr int kMaxAttempts = 3;
    for (int attempt = 0; attempt < kMaxAttempts; ++attempt) {
        if (attempt != 0) {
            std::this_thread::sleep_for(1s);
        }
        if (device_info_.refresh_physical_size()) {
            return;
        }
    }
    LogWarn << "HarmonyOS physical size remains unavailable after lazy retries";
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
    if (opposite_orientation(image_size, *physical_size)) {
        if (const auto refreshed = device_info_.refresh_physical_size()) {
            physical_size = refreshed;
        }
    }

    if (opposite_orientation(image_size, *physical_size)) {
        LogWarn << "skipping screenshot resize because its orientation differs from the physical layout" << VAR(image_size.width)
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

void HdcScreencap::set_last_method(std::string method)
{
    std::lock_guard lock(mutex_);
    last_method_ = std::move(method);
}

MAA_CTRL_UNIT_NS_END
