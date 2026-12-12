#include "MaaFramework/MaaAPI.h"

#include <meojson/json.hpp>

#include "Controller/ControllerAgent.h"
#include "Global/OptionMgr.h"
#include "Global/PluginMgr.h"
#include "LibraryHolder/ControlUnit.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
#include "Resource/ResourceMgr.h"
#include "Tasker/Tasker.h"

MaaController* MaaAdbControllerCreate(
    const char* adb_path,
    const char* address,
    MaaAdbScreencapMethod screencap_methods,
    MaaAdbInputMethod input_methods,
    const char* config,
    const char* agent_path)
{
    LogFunc << VAR(adb_path) << VAR(address) << VAR(screencap_methods) << VAR(input_methods) << VAR(config) << VAR(agent_path);

    if (!adb_path || !address) {
        LogError << "adb_path or address is null";
        return nullptr;
    }

    if (!config) {
        LogError << "config is null";
        return nullptr;
    }

    if (!agent_path) {
        LogError << "agent_path is null";
        return nullptr;
    }

    auto control_unit =
        MAA_NS::AdbControlUnitLibraryHolder::create_control_unit(adb_path, address, screencap_methods, input_methods, config, agent_path);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaHarmonyOSControllerCreate(
    const char* hdc_path,
    const char* hdc_serial,
    MaaHarmonyOSScreencapMethod screencap_methods,
    MaaHarmonyOSInputMethod input_methods,
    const char* config,
    const char* agent_path)
{
    if (!hdc_path || !hdc_serial || !config || !agent_path) {
        LogError << "hdc_path, hdc_serial, config and agent_path must not be null";
        return nullptr;
    }

    if ((screencap_methods & ~MaaHarmonyOSScreencapMethod_All) != MaaHarmonyOSScreencapMethod_None
        || (input_methods & ~MaaHarmonyOSInputMethod_All) != MaaHarmonyOSInputMethod_None) {
        LogError << "Unknown HarmonyOS method flags";
        return nullptr;
    }

    auto config_json = json::parse(config);
    if (!config_json || !config_json->is_object()) {
        LogError << "HarmonyOS config must be a JSON object";
        return nullptr;
    }

    LogFunc << VAR(hdc_path) << VAR(hdc_serial) << VAR(screencap_methods) << VAR(input_methods) << VAR(config) << VAR(agent_path);

    auto control_unit = MAA_NS::HarmonyOSControlUnitLibraryHolder::create_control_unit(
        hdc_path,
        hdc_serial,
        screencap_methods,
        input_methods,
        config,
        agent_path);
    if (!control_unit) {
        LogError << "Failed to create HarmonyOS control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController*
    MaaBrowserControllerCreate(MaaBrowserConnectionMode mode, const char* target_id, MaaBrowserInputMethod input_method, const char* config)
{
    auto unit = MAA_NS::BrowserControlUnitLibraryHolder::create_control_unit(mode, target_id, input_method, config);
    return unit ? new MAA_CTRL_NS::ControllerAgent(std::move(unit)) : nullptr;
}

static std::shared_ptr<MAA_CTRL_UNIT_NS::BrowserControlUnitAPI> browser_unit(MaaController* controller)
{
    auto* agent = dynamic_cast<MAA_CTRL_NS::ControllerAgent*>(controller);
    return agent ? std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::BrowserControlUnitAPI>(agent->control_unit()) : nullptr;
}

MaaBool MaaBrowserControllerFindPages(MaaController* controller, MaaStringBuffer* buffer)
{
    auto unit = browser_unit(controller);
    json::array pages;
    return unit && buffer && unit->find_pages(pages) && MaaStringBufferSet(buffer, pages.dumps().c_str());
}

MaaBool MaaBrowserControllerSetTarget(MaaController* controller, const char* target_id)
{
    auto unit = browser_unit(controller);
    return unit && target_id && unit->set_target(target_id);
}

MaaController* MaaIOSControllerCreate(
    const char* udid,
    MaaIOSScreencapMethod screencap_methods,
    MaaIOSConnectionMethod connection_method,
    const char* config_json)
{
    const char* selected_udid = udid ? udid : "";
    LogFunc << VAR(selected_udid) << VAR(screencap_methods) << VAR(connection_method);

    if (!udid || !*udid) {
        LogError << "iOS device UDID is required";
        return nullptr;
    }

    auto control_unit =
        MAA_NS::IOSControlUnitLibraryHolder::create_control_unit(selected_udid, screencap_methods, connection_method, config_json);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaWin32ControllerCreate(
    void* hWnd,
    MaaWin32ScreencapMethod screencap_method,
    MaaWin32InputMethod mouse_method,
    MaaWin32InputMethod keyboard_method)
{
    LogFunc << VAR_VOIDP(hWnd) << VAR(screencap_method) << VAR(mouse_method) << VAR(keyboard_method);

#ifndef _WIN32

    LogError << "This API " << __FUNCTION__ << " is only available on Windows";
    return nullptr;

#else

    auto control_unit = MAA_NS::Win32ControlUnitLibraryHolder::create_control_unit(hWnd, screencap_method, mouse_method, keyboard_method);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

MaaController* MaaMacOSControllerCreate(uint32_t window_id, MaaMacOSScreencapMethod screencap_method, MaaMacOSInputMethod input_method)
{
    LogFunc << VAR(window_id) << VAR(screencap_method) << VAR(input_method);

#ifndef __APPLE__

    LogError << "This API " << __FUNCTION__ << " is only available on macOS";
    return nullptr;

#else

    auto control_unit = MAA_NS::MacOSControlUnitLibraryHolder::create_control_unit(window_id, screencap_method, input_method);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

MaaController* MaaAndroidNativeControllerCreate(const char* config_json)
{
    LogFunc << VAR(config_json);

#ifndef __ANDROID__

    LogError << "This API " << __FUNCTION__ << " is only available on Android";
    return nullptr;

#else

    if (!config_json) {
        LogError << "config_json is null";
        return nullptr;
    }

    auto control_unit = MAA_NS::AndroidNativeControlUnitLibraryHolder::create_control_unit(config_json);
    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

MaaController* MaaIpcControllerCreate(const char* connection)
{
#ifdef MAA_WITH_IPC_CONTROLLER
    auto unit = MAA_NS::IpcControlUnitLibraryHolder::create_control_unit(connection);
    return unit ? new MAA_CTRL_NS::ControllerAgent(std::move(unit)) : nullptr;
#else
    std::ignore = connection;
    LogError << "IPC controller support is disabled in this build";
    return nullptr;
#endif
}

MaaController* MaaCustomControllerCreate(MaaCustomControllerCallbacks* controller, void* controller_arg)
{
    LogFunc << VAR(controller) << VAR(controller_arg);

    if (!controller) {
        LogError << "controller is null";
        return nullptr;
    }

    auto control_unit = MAA_NS::CustomControlUnitLibraryHolder::create_control_unit(controller, controller_arg);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaCustomControllerCreateV2(
    const MaaCustomControllerCallbacks* controller,
    void* controller_arg,
    uint32_t abi_version,
    MaaSize struct_size)
{
    if (abi_version != MAA_CUSTOM_CONTROLLER_ABI_VERSION) {
        LogError << "Unsupported custom controller callback ABI" << VAR(abi_version);
        return nullptr;
    }

    auto control_unit = MAA_NS::CustomControlUnitLibraryHolder::create_control_unit(controller, controller_arg, struct_size);
    if (!control_unit) {
        return nullptr;
    }
    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaCustomControllerCreateFromLibrary(const char* library_path, const char* config_json)
{
    if (!library_path || !*library_path) {
        LogError << "Custom controller library path is required";
        return nullptr;
    }
    LogFunc << VAR(library_path);

    auto control_unit = MAA_NS::CustomControlUnitLibraryHolder::create_control_unit_from_library(
        MAA_NS::path(library_path),
        config_json ? config_json : "{}");
    if (!control_unit) {
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaDbgControllerCreate(const char* read_path)
{
    LogFunc << VAR(read_path);

    if (!read_path) {
        LogError << "read_path is null";
        return nullptr;
    }

    auto control_unit = MAA_NS::DbgControlUnitLibraryHolder::create_control_unit(read_path);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaReplayControllerCreate(const char* recording_path)
{
    LogFunc << VAR(recording_path);

    if (!recording_path) {
        LogError << "recording_path is null";
        return nullptr;
    }

    auto control_unit = MAA_NS::ReplayControlUnitLibraryHolder::create_control_unit(recording_path);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaRecordControllerCreate(MaaController* inner, const char* recording_path)
{
    LogFunc << VAR_VOIDP(inner) << VAR(recording_path);

    if (!inner) {
        LogError << "inner controller is null";
        return nullptr;
    }

    if (!recording_path) {
        LogError << "recording_path is null";
        return nullptr;
    }

    auto* agent = dynamic_cast<MAA_CTRL_NS::ControllerAgent*>(inner);
    if (!agent) {
        LogError << "inner is not a ControllerAgent";
        return nullptr;
    }

    auto inner_unit = agent->control_unit();
    if (!inner_unit) {
        LogError << "inner control unit is null";
        return nullptr;
    }

    auto control_unit = MAA_NS::RecordControlUnitLibraryHolder::create_control_unit(std::move(inner_unit), recording_path);
    if (!control_unit) {
        LogError << "Failed to create record control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaPlayCoverControllerCreate(const char* address, const char* uuid)
{
    LogFunc << VAR(address) << VAR(uuid);

    if (!address) {
        LogError << "address is null";
        return nullptr;
    }

    if (!uuid) {
        LogError << "uuid is null";
        return nullptr;
    }

    auto control_unit = MAA_NS::PlayCoverControlUnitLibraryHolder::create_control_unit(address, uuid);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
}

MaaController* MaaGamepadControllerCreate(void* hWnd, MaaGamepadType gamepad_type, MaaWin32ScreencapMethod screencap_method)
{
    LogFunc << VAR_VOIDP(hWnd) << VAR(gamepad_type) << VAR(screencap_method);

#ifndef _WIN32

    LogError << "This API " << __FUNCTION__ << " is only available on Windows";
    return nullptr;

#else

    auto control_unit = MAA_NS::GamepadControlUnitLibraryHolder::create_control_unit(hWnd, gamepad_type, screencap_method);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

MaaController* MaaWlRootsControllerCreate(const char* wlr_socket_path, MaaBool use_win32_vk_code)
{
    LogFunc << VAR(wlr_socket_path) << VAR(use_win32_vk_code);

#ifndef __linux__

    LogError << "This API " << __FUNCTION__ << " is only available on Linux";
    return nullptr;

#else

    auto control_unit = MAA_NS::WlRootsControlUnitLibraryHolder::create_control_unit(wlr_socket_path, use_win32_vk_code);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

MaaController* MaaLinuxControllerCreate(const char* config_json)
{
    LogFunc << VAR(config_json);

#ifndef __linux__

    LogError << "This API " << __FUNCTION__ << " is only available on Linux";
    return nullptr;

#else

    auto control_unit = MAA_NS::LinuxControlUnitLibraryHolder::create_control_unit(config_json);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

MaaController* MaaKWinControllerCreate(const char* device_node, int screen_width, int screen_height, MaaBool use_win32_vk_code)
{
    LogFunc << VAR(device_node) << VAR(screen_width) << VAR(screen_height) << VAR(use_win32_vk_code);

#ifndef __linux__

    LogError << "This API " << __FUNCTION__ << " is only available on Linux";
    return nullptr;

#else

    if (!device_node) {
        LogError << "device_node is null";
        return nullptr;
    }

    if (screen_width <= 0 || screen_height <= 0) {
        LogError << "Invalid screen dimensions" << VAR(screen_width) << VAR(screen_height);
        return nullptr;
    }

    auto control_unit =
        MAA_NS::KWinControlUnitLibraryHolder::create_control_unit(device_node, screen_width, screen_height, use_win32_vk_code);

    if (!control_unit) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return new MAA_CTRL_NS::ControllerAgent(std::move(control_unit));
#endif
}

void MaaControllerDestroy(MaaController* ctrl)
{
    LogFunc << VAR_VOIDP(ctrl);

    if (ctrl == nullptr) {
        LogError << "handle is null";
        return;
    }

    delete ctrl;
}

MaaResource* MaaResourceCreate()
{
    LogFunc;

    return new MAA_RES_NS::ResourceMgr;
}

void MaaResourceDestroy(MaaResource* res)
{
    LogFunc << VAR_VOIDP(res);

    if (res == nullptr) {
        LogError << "handle is null";
        return;
    }

    delete res;
}

MaaTasker* MaaTaskerCreate()
{
    LogFunc;

    return new MAA_NS::Tasker;
}

void MaaTaskerDestroy(MaaTasker* tasker)
{
    LogFunc << VAR_VOIDP(tasker);

    if (tasker == nullptr) {
        LogError << "handle is null";
        return;
    }

    delete tasker;
}

MaaBool MaaGlobalSetOption(MaaGlobalOption key, MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogFunc << VAR(key) << VAR_VOIDP(value) << VAR(val_size);

    return MAA_GLOBAL_NS::OptionMgr::get_instance().set_option(key, value, val_size);
}

MaaBool MaaGlobalLoadPlugin(const char* library_path)
{
    LogFunc << VAR(library_path);

    if (!library_path) {
        LogError << "library_path is null";
        return false;
    }

    return MAA_GLOBAL_NS::PluginMgr::get_instance().load(MAA_NS::path(library_path));
}

MaaBool MaaGlobalGetPluginList(MaaStringListBuffer* buffer)
{
    if (!buffer) {
        return false;
    }
    MaaStringListBufferClear(buffer);
    auto* item = MaaStringBufferCreate();
    for (const auto& name : MAA_GLOBAL_NS::PluginMgr::get_instance().get_names()) {
        MaaStringBufferSet(item, name.c_str());
        MaaStringListBufferAppend(buffer, item);
    }
    MaaStringBufferDestroy(item);
    return true;
}

MaaBool MaaGlobalFlushPlugins()
{
    return MAA_GLOBAL_NS::PluginMgr::get_instance().flush();
}

MaaBool MaaGlobalShutdownPlugins()
{
    return MAA_GLOBAL_NS::PluginMgr::get_instance().shutdown();
}

MaaBool MaaSetGlobalOption(MaaGlobalOption key, MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogError << "Deprecated API, use MaaGlobalSetOption instead";

    return MaaGlobalSetOption(key, value, val_size);
}
