#include "HdcShellInput.h"

#include <algorithm>
#include <cctype>
#include <format>

#include "Base/HdcOutput.h"
#include "HarmonyOSKeyMap.h"
#include "MaaUtils/Logger.h"

using namespace std::chrono_literals;

MAA_CTRL_UNIT_NS_BEGIN

namespace
{

constexpr auto kInputTimeout = 20s;

} // namespace

HdcShellInput::HdcShellInput(const HdcConnection& connection, MaaHarmonyOSInputMethod input_methods)
    : connection_(connection)
    , input_methods_(input_methods)
{
}

MaaControllerFeature HdcShellInput::get_features() const
{
    return MaaControllerFeature_None;
}

bool HdcShellInput::run_ui_input(const std::string& command) const
{
    if (input_methods_ != MaaHarmonyOSInputMethod_HdcShell) {
        LogError << "HdcShellInput requires exactly MaaHarmonyOSInputMethod_HdcShell" << VAR(input_methods_);
        return false;
    }

    std::string output;
    if (!connection_.run_shell(command, kInputTimeout, output)) {
        LogError << "HarmonyOS input command failed" << VAR(command);
        return false;
    }
    if (!hdc_output::input_ok(output)) {
        LogError << "HarmonyOS input command returned an error" << VAR(command) << VAR(output);
        return false;
    }
    return true;
}

bool HdcShellInput::click(int x, int y)
{
    LogInfo << VAR(x) << VAR(y);
    return run_ui_input(std::format("uitest uiInput click {} {}", x, y));
}

bool HdcShellInput::swipe(int x1, int y1, int x2, int y2, int duration)
{
    const int velocity = hdc_output::swipe_duration_to_velocity(x1, y1, x2, y2, duration);
    LogInfo << VAR(x1) << VAR(y1) << VAR(x2) << VAR(y2) << VAR(duration) << VAR(velocity);
    return run_ui_input(std::format("uitest uiInput swipe {} {} {} {} {}", x1, y1, x2, y2, velocity));
}

bool HdcShellInput::touch_down(int contact, int x, int y, int pressure)
{
    LogError << "HdcShellInput does not support touch_down" << VAR(contact) << VAR(x) << VAR(y) << VAR(pressure);
    return false;
}

bool HdcShellInput::touch_move(int contact, int x, int y, int pressure)
{
    LogError << "HdcShellInput does not support touch_move" << VAR(contact) << VAR(x) << VAR(y) << VAR(pressure);
    return false;
}

bool HdcShellInput::touch_up(int contact)
{
    LogError << "HdcShellInput does not support touch_up" << VAR(contact);
    return false;
}

bool HdcShellInput::click_key(int key)
{
    const int harmonyos_key = android_to_harmonyos_keycode(key);
    if (harmonyos_key < 0) {
        LogError << "Android keycode has no HarmonyOS equivalent" << VAR(key);
        return false;
    }

    LogInfo << VAR(key) << VAR(harmonyos_key);
    return run_ui_input(std::format("uitest uiInput keyEvent {}", harmonyos_key));
}

bool HdcShellInput::input_text(const std::string& text)
{
    if (text.find('\0') != std::string::npos) {
        LogError << "HarmonyOS text input rejects embedded NUL characters";
        return false;
    }

    const bool has_control_character = std::ranges::any_of(text, [](unsigned char ch) { return std::iscntrl(ch) != 0; });
    if (has_control_character) {
        LogWarn << "HarmonyOS text input contains control characters; delivery is best-effort";
    }

    LogInfo << VAR(text);
    return run_ui_input(std::format("uitest uiInput text {}", hdc_output::shell_quote(text)));
}

bool HdcShellInput::key_down(int key)
{
    LogError << "HdcShellInput does not support key_down" << VAR(key);
    return false;
}

bool HdcShellInput::key_up(int key)
{
    LogError << "HdcShellInput does not support key_up" << VAR(key);
    return false;
}

MAA_CTRL_UNIT_NS_END
