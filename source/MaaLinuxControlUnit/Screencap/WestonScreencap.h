#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "Base/UnitBase.h"

MAA_CTRL_UNIT_NS_BEGIN

class WestonScreencap : public ScreencapBase
{
public:
    explicit WestonScreencap(std::string socket_path);
    ~WestonScreencap() override;

    static std::string resolve_socket_path(std::string_view name);

    bool init() override;
    bool screencap(cv::Mat& image) override;

private:
    struct Connection;

    std::string socket_path_;
    std::unique_ptr<Connection> connection_;
};

MAA_CTRL_UNIT_NS_END
