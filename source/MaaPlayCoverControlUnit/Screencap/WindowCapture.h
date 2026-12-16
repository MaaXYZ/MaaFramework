#pragma once

#include <memory>

#include "Common/Conf.h"
#include "MaaUtils/NoWarningCVMat.hpp"

MAA_CTRL_UNIT_NS_BEGIN

class PlayToolsClient;

class WindowCapture
{
public:
    WindowCapture();
    ~WindowCapture();
    bool screencap(PlayToolsClient& client, cv::Mat& image);
    void reset();

private:
    struct Stream;
    std::unique_ptr<Stream> stream_;
    bool warned_permission_ = false;
};

MAA_CTRL_UNIT_NS_END
