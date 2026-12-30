#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string_view>

#include "Base/HdcFileTransfer.h"
#include "General/HdcDeviceInfo.h"
#include "MaaFramework/MaaDef.h"
#include "MaaUtils/NoWarningCVMat.hpp"

MAA_CTRL_UNIT_NS_BEGIN

class HdcScreencap
{
public:
    HdcScreencap(const HdcConnection& connection, HdcDeviceInfo& device_info, MaaHarmonyOSScreencapMethod methods);

    bool screencap(cv::Mat& image);
    void cleanup_temp_files();
    void reset_session();

private:
    enum class CaptureOutcome
    {
        Success,
        ToolFailure,
        TransportFailure,
        Disconnected,
    };

    bool capture_snapshot(cv::Mat& image);
    bool capture_screencap(cv::Mat& image);
    CaptureOutcome capture_snapshot_inline(cv::Mat& image);
    CaptureOutcome capture_screencap_inline(cv::Mat& image);
    CaptureOutcome capture_snapshot_via_recv(cv::Mat& image);
    CaptureOutcome capture_screencap_via_recv(cv::Mat& image);
    bool normalize_captured(cv::Mat& captured, cv::Mat& image);
    bool receive_and_decode_keeping_device(const HdcTempFile& file, cv::Mat& image);
    bool decode_payload(std::string_view payload, cv::Mat& image);
    void refresh_physical_size_if_needed(const cv::Size& image_size);
    bool normalize_physical_size(cv::Mat& image);

    const HdcConnection& connection_;
    HdcDeviceInfo& device_info_;
    const MaaHarmonyOSScreencapMethod methods_;
    HdcFileTransfer files_;
    const uint64_t instance_id_;

    // Serializes whole captures and temporary-file cleanup; it is ordered before
    // mutex_, device_info_, files_ and connection_ and must never be taken while
    // one of them is held.
    std::mutex capture_mutex_;
    bool inline_snapshot_disabled_ = false;
    bool inline_screencap_disabled_ = false;

    mutable std::mutex mutex_;
    std::optional<cv::Size> stable_raw_size_;
    std::optional<cv::Size> pending_same_aspect_raw_size_;
    std::optional<cv::Size> backoff_raw_size_;
    int refresh_failures_ = 0;
    int frames_since_failure_ = 0;
};

MAA_CTRL_UNIT_NS_END
