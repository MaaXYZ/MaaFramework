#pragma once

#include <mutex>
#include <optional>
#include <string>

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
    std::string last_method() const;

private:
    bool capture_snapshot(cv::Mat& image);
    bool capture_screencap(cv::Mat& image);
    bool capture_and_normalize(bool snapshot, cv::Mat& image);
    bool receive_and_decode(const HdcTempFile& file, cv::Mat& image);
    void refresh_physical_size_if_needed(const cv::Size& image_size);
    bool normalize_physical_size(cv::Mat& image);
    void set_last_method(std::string method);

    const HdcConnection& connection_;
    HdcDeviceInfo& device_info_;
    const MaaHarmonyOSScreencapMethod methods_;
    HdcFileTransfer files_;

    mutable std::mutex mutex_;
    std::optional<cv::Size> stable_raw_size_;
    std::optional<cv::Size> backoff_raw_size_;
    int refresh_failures_ = 0;
    int frames_since_failure_ = 0;
    std::string last_method_;
};

MAA_CTRL_UNIT_NS_END
