#include "LinuxControlUnitMgr.h"

#include "Input/EiInput.h"
#include "Input/NoneInput.h"
#include "Input/UInput.h"
#include "Input/VkToEvdev.h"
#include "Input/WlrInput.h"
#include "Screencap/ExtImageScreencap.h"
#include "Screencap/NoneScreencap.h"
#include "Screencap/PipeWireScreencap.h"
#include "Screencap/WestonScreencap.h"
#include "Screencap/WlrScreencap.h"

#include "MaaUtils/Logger.h"
#include "MaaUtils/ScopeLeave.hpp"

MAA_CTRL_UNIT_NS_BEGIN

LinuxControlUnitMgr::LinuxControlUnitMgr(const LinuxControlUnitConfig& config)
    : config_(config)
{
}

LinuxControlUnitMgr::~LinuxControlUnitMgr()
{
    reset_connection();
}

bool LinuxControlUnitMgr::connect()
{
    reset_connection();
    OnScopeLeave([this]() {
        if (!connected_) {
            reset_connection();
        }
    });

    if (config_.screencap_method == MaaLinuxScreencapMethod_Wlr || config_.screencap_method == MaaLinuxScreencapMethod_ExtImage
        || config_.screencap_method == MaaLinuxScreencapMethod_Weston || config_.input_method == MaaLinuxInputMethod_Wlr) {
        if (!create_wl_client()) {
            LogError << "Failed to create WaylandClient";
            return false;
        }
    }

    if (!create_screencap()) {
        return false;
    }
    if (!create_input()) {
        return false;
    }

    if (!screencap_->init()) {
        LogError << "Failed to init screencap";
        return false;
    }
    if (!input_->init()) {
        LogError << "Failed to init input";
        return false;
    }

    connected_ = true;
    return true;
}

void LinuxControlUnitMgr::reset_connection()
{
    connected_ = false;
    input_.reset();
    screencap_.reset();
    wl_client_.reset();
}

bool LinuxControlUnitMgr::connected() const
{
    return connected_;
}

bool LinuxControlUnitMgr::request_uuid(std::string& uuid)
{
    std::stringstream ss;
    switch (config_.screencap_method) {
    case MaaLinuxScreencapMethod_Wlr:
    case MaaLinuxScreencapMethod_ExtImage:
        ss << config_.wlr_socket_path;
        break;
    case MaaLinuxScreencapMethod_Weston:
        ss << "weston:" << config_.weston_socket_path;
        break;
    case MaaLinuxScreencapMethod_PipeWire:
        ss << config_.pw_socket_fd << '_' << config_.pw_node_id;
        break;
    default:
        ss << "-1";
        break;
    }
    ss << '_';
    switch (config_.input_method) {
    case MaaLinuxInputMethod_Wlr:
        ss << config_.wlr_socket_path;
        break;
    case MaaLinuxInputMethod_UInput:
        ss << config_.uinput_path;
        break;
    case MaaLinuxInputMethod_Libei:
        ss << config_.eis_socket_path;
        break;
    default:
        ss << "-1";
        break;
    }

    uuid = std::move(ss).str();

    return true;
}

MaaControllerFeature LinuxControlUnitMgr::get_features() const
{
    MaaControllerFeature feat = MaaControllerFeature_None;
    if (input_) {
        feat |= input_->get_features()
                & (MaaControllerFeature_UseMouseDownAndUpInsteadOfClick | MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick);
    }
    return feat;
}

bool LinuxControlUnitMgr::start_app(const std::string& intent)
{
    // TODO
    std::ignore = intent;

    return false;
}

bool LinuxControlUnitMgr::stop_app(const std::string& intent)
{
    // TODO
    std::ignore = intent;

    return false;
}

bool LinuxControlUnitMgr::screencap(cv::Mat& image)
{
    if (!screencap_) {
        LogError << "screencap_ is null";
        return false;
    }

    return screencap_->screencap(image);
}

bool LinuxControlUnitMgr::click(int x, int y)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->click(x, y);
}

bool LinuxControlUnitMgr::swipe(int x1, int y1, int x2, int y2, int duration)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->swipe(x1, y1, x2, y2, duration);
}

bool LinuxControlUnitMgr::touch_down(int contact, int x, int y, int pressure)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->touch_down(contact, x, y, pressure);
}

bool LinuxControlUnitMgr::touch_move(int contact, int x, int y, int pressure)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->touch_move(contact, x, y, pressure);
}

bool LinuxControlUnitMgr::touch_up(int contact)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->touch_up(contact);
}

bool LinuxControlUnitMgr::click_key(int key)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->click_key(key);
}

bool LinuxControlUnitMgr::input_text(const std::string& text)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->input_text(text);
}

bool LinuxControlUnitMgr::key_down(int key)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }
    const int evdev_key = translate_key(key);

    return input_->key_down(evdev_key);
}

bool LinuxControlUnitMgr::key_up(int key)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }
    const int evdev_key = translate_key(key);

    return input_->key_up(evdev_key);
}

bool LinuxControlUnitMgr::scroll(int dx, int dy)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    return input_->scroll(dx, dy);
}

bool LinuxControlUnitMgr::relative_move(int dx, int dy)
{
    if (!input_) {
        LogError << "input_ is null";
        return false;
    }

    auto relative_move_input = std::dynamic_pointer_cast<RelativeMoveInput>(input_);
    if (!relative_move_input) {
        LogError << "relative_move is not supported by the current input method";
        return false;
    }

    return relative_move_input->relative_move(dx, dy);
}

bool LinuxControlUnitMgr::inactive()
{
    LogFunc;

    if (screencap_) {
        screencap_->inactive();
    }
    if (input_) {
        input_->inactive();
    }

    return true;
}

json::object LinuxControlUnitMgr::get_info() const
{
    const json::object type = { { "type", "linux" } };
    return type | config_.to_json().as_object();
}

bool LinuxControlUnitMgr::create_screencap()
{
    switch (config_.screencap_method) {
    case MaaLinuxScreencapMethod_None:
        screencap_ = std::make_shared<NoneScreencap>();
        return true;
    case MaaLinuxScreencapMethod_Wlr:
        screencap_ = std::make_shared<WlrScreencap>(wl_client_);
        return true;
    case MaaLinuxScreencapMethod_ExtImage:
        screencap_ = std::make_shared<ExtImageScreencap>(wl_client_);
        return true;
    case MaaLinuxScreencapMethod_Weston:
        screencap_ = std::make_shared<WestonScreencap>(wl_client_);
        return true;
    case MaaLinuxScreencapMethod_PipeWire:
        if (config_.pw_socket_fd < 0 && config_.pw_node_id == 0) {
            // 无 portal fd 时必须显式指定节点, 否则会误连到任意节点
            LogError << "pw_node_id required when no portal fd is provided";
            return false;
        }
        screencap_ = std::make_shared<PipeWireScreencap>(config_.pw_socket_fd, config_.pw_node_id);
        return true;
    default:
        LogError << "Unknown Screencap Method" << VAR(config_.screencap_method);
        return false;
    }
}

bool LinuxControlUnitMgr::create_input()
{
    switch (config_.input_method) {
    case MaaLinuxInputMethod_None:
        input_ = std::make_shared<NoneInput>();
        return true;
    case MaaLinuxInputMethod_Wlr:
        input_ = std::make_shared<WlrInput>(wl_client_);
        return true;
    case MaaLinuxInputMethod_UInput:
        input_ = std::make_shared<UInput>(config_.uinput_path, config_.uinput_screen_width, config_.uinput_screen_height);
        return true;
    case MaaLinuxInputMethod_Libei:
        input_ = std::make_shared<EiInput>(config_.eis_socket_path);
        return true;
    default:
        LogError << "Unknown Input Method" << VAR(config_.input_method);
        return false;
    }
}

bool LinuxControlUnitMgr::create_wl_client()
{
    if (wl_client_ != nullptr) {
        return true;
    }

    uint32_t requirements = WlProtocolRequirement_None;
    if (config_.screencap_method == MaaLinuxScreencapMethod_Wlr) {
        requirements |= WlProtocolRequirement_WlrScreencopy;
    }
    if (config_.screencap_method == MaaLinuxScreencapMethod_ExtImage) {
        requirements |= WlProtocolRequirement_ExtImageCapture;
    }
    if (config_.screencap_method == MaaLinuxScreencapMethod_Weston) {
        requirements |= WlProtocolRequirement_WestonCapture;
    }
    if (config_.input_method == MaaLinuxInputMethod_Wlr) {
        requirements |= WlProtocolRequirement_VirtualKeyboard | WlProtocolRequirement_VirtualPointer;
    }

    // Weston connects to its own configurable socket; every other backend
    // shares the wlroots socket. The combinations never mix, since a single
    // screencap method is selected per controller. Both are passed through
    // as-is: libwayland resolves a relative name under XDG_RUNTIME_DIR.
    const auto& socket_path =
        config_.screencap_method == MaaLinuxScreencapMethod_Weston ? config_.weston_socket_path : config_.wlr_socket_path;
    if (config_.screencap_method == MaaLinuxScreencapMethod_Weston && config_.weston_socket_path.empty()) {
        // Socket discovery is the Toolkit's job (MaaToolkitDesktopWindowFindAll);
        // the control unit only connects to an explicit path.
        LogError << "weston_socket_path is required for Weston screencap,"
                 << " discover online compositors with MaaToolkitDesktopWindowFindAll";
        return false;
    }

    wl_client_ = std::make_shared<WaylandClient>();
    return wl_client_->connect(socket_path, requirements);
}

int LinuxControlUnitMgr::translate_key(int key) const
{
    if (!config_.use_win32_vk_code) {
        return key;
    }

    return vk_to_evdev(key);
}

MAA_CTRL_UNIT_NS_END
