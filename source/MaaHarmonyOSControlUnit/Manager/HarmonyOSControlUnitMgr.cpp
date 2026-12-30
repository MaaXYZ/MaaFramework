#include "HarmonyOSControlUnitMgr.h"

#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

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
    , connection_(hdc_path_, hdc_serial_)
    , device_info_(connection_)
    , activity_(connection_)
    , screencap_(connection_, device_info_, screencap_methods_)
    , input_(connection_, input_methods_)
{
}

bool HarmonyOSControlUnitMgr::connect()
{
    screencap_.reset_session();
    if (!connection_.connect()) {
        return false;
    }

    // A session that died mid-command may still hold device-side temporary
    // files whose rm could not run while disconnected. Retry them right after
    // the link is back rather than waiting for inactive() or destruction; the
    // queues are empty on a clean start, so this costs no hdc calls.
    screencap_.cleanup_temp_files();
    device_info_.cleanup_temp_files();

    activity_.reset();
    // A handle created with screencap_methods == None never captures, so running
    // the ~1.1 s uitest dumpLayout on connect() would be pure overhead and would
    // contend for the device-side uitest service. Handles with capture enabled
    // still refresh the physical size on connect() and lazily in HdcScreencap.
    if (screencap_methods_ == MaaHarmonyOSScreencapMethod_None) {
        return true;
    }
    if (!device_info_.refresh_physical_size()) {
        LogWarn << "connected without physical display size; screencap will retry lazily";
    }
    return true;
}

bool HarmonyOSControlUnitMgr::connected() const
{
    return connection_.connected();
}

bool HarmonyOSControlUnitMgr::request_uuid(std::string& uuid)
{
    return connection_.request_uuid(uuid);
}

MaaControllerFeature HarmonyOSControlUnitMgr::get_features() const
{
    return input_.get_features();
}

bool HarmonyOSControlUnitMgr::start_app(const std::string& intent)
{
    return activity_.start_app(intent);
}

bool HarmonyOSControlUnitMgr::stop_app(const std::string& intent)
{
    return activity_.stop_app(intent);
}

bool HarmonyOSControlUnitMgr::screencap(cv::Mat& image)
{
    return screencap_.screencap(image);
}

bool HarmonyOSControlUnitMgr::click(int x, int y)
{
    return input_.click(x, y);
}

bool HarmonyOSControlUnitMgr::swipe(int x1, int y1, int x2, int y2, int duration)
{
    return input_.swipe(x1, y1, x2, y2, duration);
}

bool HarmonyOSControlUnitMgr::touch_down(int contact, int x, int y, int pressure)
{
    return input_.touch_down(contact, x, y, pressure);
}

bool HarmonyOSControlUnitMgr::touch_move(int contact, int x, int y, int pressure)
{
    return input_.touch_move(contact, x, y, pressure);
}

bool HarmonyOSControlUnitMgr::touch_up(int contact)
{
    return input_.touch_up(contact);
}

bool HarmonyOSControlUnitMgr::click_key(int key)
{
    return input_.click_key(key);
}

bool HarmonyOSControlUnitMgr::input_text(const std::string& text)
{
    return input_.input_text(text);
}

bool HarmonyOSControlUnitMgr::key_down(int key)
{
    return input_.key_down(key);
}

bool HarmonyOSControlUnitMgr::key_up(int key)
{
    return input_.key_up(key);
}

bool HarmonyOSControlUnitMgr::inactive()
{
    // inactive() runs after every task while the controller queue is empty
    // (Tasker.cpp). Dropping the monitor here would break the next task and
    // throw away the physical-size cache, so only leftover temporary files are
    // cleaned; the session itself ends on destruction or an explicit reconnect.
    screencap_.cleanup_temp_files();
    device_info_.cleanup_temp_files();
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

bool HarmonyOSControlUnitMgr::find_device(std::vector<std::string>& devices)
{
    return connection_.find_device(devices);
}

bool HarmonyOSControlUnitMgr::find_device(std::vector<std::string>& devices, std::chrono::milliseconds timeout)
{
    return connection_.find_device(devices, timeout);
}

bool HarmonyOSControlUnitMgr::query_device_model(const std::string& serial, std::string& model, std::chrono::milliseconds timeout)
{
    return connection_.query_device_model(serial, model, timeout);
}

bool HarmonyOSControlUnitMgr::try_connect_target(const std::string& serial, std::chrono::milliseconds timeout)
{
    return connection_.try_connect_target(serial, timeout);
}

bool HarmonyOSControlUnitMgr::shell(const std::string& cmd, std::string& output, std::chrono::milliseconds timeout)
{
    return connection_.run_shell(cmd, timeout, output);
}

MAA_CTRL_UNIT_NS_END
