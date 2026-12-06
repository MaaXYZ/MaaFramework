#pragma once

#include <mutex>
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
    bool receive_and_decode(const HdcTempFile& file, cv::Mat& image);
    void ensure_physical_size();
    bool normalize_physical_size(cv::Mat& image);
    void set_last_method(std::string method);

    const HdcConnection& connection_;
    HdcDeviceInfo& device_info_;
    const MaaHarmonyOSScreencapMethod methods_;
    HdcFileTransfer files_;

    mutable std::mutex mutex_;
    bool physical_size_retry_done_ = false;
    std::string last_method_;
};

MAA_CTRL_UNIT_NS_END
