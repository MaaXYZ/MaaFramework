#pragma once

#include "Base/UnitBase.h"
#include "MaaUtils/SafeWindows.hpp"

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class ScreenDCScreencap : public ScreencapBase
{
public:
    explicit ScreenDCScreencap(HWND hwnd)
        : hwnd_(hwnd)
    {
    }

    virtual ~ScreenDCScreencap() override = default;

public: // from ScreencapBase
    virtual std::optional<cv::Mat> screencap() override;

private:
    bool locate_client_area(RECT& rect, POINT& origin) const;

    HWND hwnd_ = nullptr;
};

MAA_CTRL_UNIT_NS_END
