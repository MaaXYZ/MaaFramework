#include "HarmonyOSControlUnitMgr.h"

#include <string_view>

#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

namespace
{
bool not_implemented(std::string_view operation)
{
    LogError << "HarmonyOS control unit operation is not implemented" << operation;
    return false;
}
}

MAA_CTRL_UNIT_NS_BEGIN

HarmonyOSControlUnitMgr::HarmonyOSControlUnitMgr(
    std::filesystem::path hdc_path,
    std::string hdc_serial,
    MaaHarmonyOSScreencapMethod screencap_methods,
    MaaHarmonyOSInputMethod input_methods,
    json::object config,
    std::filesystem::path agent_path)
    : hdc_path_(std::move(hdc_path))
    , hdc_serial_(std::move(hdc_serial))
    , screencap_methods_(screencap_methods)
    , input_methods_(input_methods)
    , config_(std::move(config))
    , agent_path_(std::move(agent_path))
{
}

bool HarmonyOSControlUnitMgr::connect()
{
    return not_implemented("connect");
}

bool HarmonyOSControlUnitMgr::connected() const
{
    return false;
}

bool HarmonyOSControlUnitMgr::request_uuid(std::string&)
{
    return not_implemented("request_uuid");
}

MaaControllerFeature HarmonyOSControlUnitMgr::get_features() const
{
    return MaaControllerFeature_None;
}

bool HarmonyOSControlUnitMgr::start_app(const std::string&)
{
    return not_implemented("start_app");
}

bool HarmonyOSControlUnitMgr::stop_app(const std::string&)
{
    return not_implemented("stop_app");
}

bool HarmonyOSControlUnitMgr::screencap(cv::Mat&)
{
    return not_implemented("screencap");
}

bool HarmonyOSControlUnitMgr::click(int, int)
{
    return not_implemented("click");
}

bool HarmonyOSControlUnitMgr::swipe(int, int, int, int, int)
{
    return not_implemented("swipe");
}

bool HarmonyOSControlUnitMgr::touch_down(int, int, int, int)
{
    return not_implemented("touch_down");
}

bool HarmonyOSControlUnitMgr::touch_move(int, int, int, int)
{
    return not_implemented("touch_move");
}

bool HarmonyOSControlUnitMgr::touch_up(int)
{
    return not_implemented("touch_up");
}

bool HarmonyOSControlUnitMgr::click_key(int)
{
    return not_implemented("click_key");
}

bool HarmonyOSControlUnitMgr::input_text(const std::string&)
{
    return not_implemented("input_text");
}

bool HarmonyOSControlUnitMgr::key_down(int)
{
    return not_implemented("key_down");
}

bool HarmonyOSControlUnitMgr::key_up(int)
{
    return not_implemented("key_up");
}

bool HarmonyOSControlUnitMgr::inactive()
{
    return true;
}

json::object HarmonyOSControlUnitMgr::get_info() const
{
    json::object info;
    info["type"] = "harmonyos";
    info["hdc_path"] = MAA_NS::path_to_utf8_string(hdc_path_);
    info["hdc_serial"] = hdc_serial_;
    info["screencap_methods"] = static_cast<int64_t>(screencap_methods_);
    info["input_methods"] = static_cast<int64_t>(input_methods_);
    info["agent_path"] = MAA_NS::path_to_utf8_string(agent_path_);
    info["config"] = config_;
    return info;
}

bool HarmonyOSControlUnitMgr::find_device(std::vector<std::string>&)
{
    return not_implemented("find_device");
}

bool HarmonyOSControlUnitMgr::shell(const std::string&, std::string&, std::chrono::milliseconds)
{
    return not_implemented("shell");
}

MAA_CTRL_UNIT_NS_END
