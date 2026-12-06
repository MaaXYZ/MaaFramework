#pragma once

#include <mutex>
#include <optional>
#include <string_view>

#include "Base/HdcFileTransfer.h"
#include "MaaUtils/NoWarningCVMat.hpp"

MAA_CTRL_UNIT_NS_BEGIN

class HdcDeviceInfo
{
public:
    explicit HdcDeviceInfo(const HdcConnection& connection);

    void cleanup_temp_files();
    void reset();
    std::optional<cv::Size> physical_size() const;
    std::optional<cv::Size> refresh_physical_size();

    static std::optional<cv::Size> parse_layout_bounds(std::string_view content);

private:
    const HdcConnection& connection_;
    HdcFileTransfer files_;

    mutable std::mutex mutex_;
    std::optional<cv::Size> physical_size_;
};

MAA_CTRL_UNIT_NS_END
