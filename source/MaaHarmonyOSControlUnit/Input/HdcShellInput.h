#pragma once

#include <string>

#include "Common/Conf.h"
#include "General/HdcConnection.h"
#include "MaaFramework/MaaDef.h"

MAA_CTRL_UNIT_NS_BEGIN

class HdcShellInput
{
public:
    HdcShellInput(const HdcConnection& connection, MaaHarmonyOSInputMethod input_methods);

    MaaControllerFeature get_features() const;

    bool click(int x, int y);
    bool swipe(int x1, int y1, int x2, int y2, int duration);

    bool touch_down(int contact, int x, int y, int pressure);
    bool touch_move(int contact, int x, int y, int pressure);
    bool touch_up(int contact);

    bool click_key(int key);
    bool input_text(const std::string& text);

    bool key_down(int key);
    bool key_up(int key);

private:
    bool run_ui_input(const std::string& command) const;

private:
    const HdcConnection& connection_;
    const MaaHarmonyOSInputMethod input_methods_;
};

MAA_CTRL_UNIT_NS_END
