#pragma once

#include "Base/UnitBase.h"
#include "MaaUtils/SafeWindows.hpp"

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class PrintWindowScreencap : public ScreencapBase
{
public:
    explicit PrintWindowScreencap(HWND hwnd)
        : hwnd_(hwnd)
    {
    }

    virtual ~PrintWindowScreencap() override = default;

public: // from ScreencapBase
    virtual std::optional<cv::Mat> screencap() override;

private:
    std::optional<cv::Mat> capture_window(HWND hwnd);

    HWND hwnd_ = nullptr;
    HWND last_dpi_switch_failed_hwnd_ = nullptr;
};

MAA_CTRL_UNIT_NS_END
