#include "MaaFramework/MaaAPI.h"

#include <algorithm>
#include <cstring>
#include <exception>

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

    if (!hWnd) {
        LogWarn << "hWnd is nullptr";
    }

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

MaaController* MaaCustomControllerCreateWithRelease(
    const MaaCustomControllerCallbacks* callbacks,
    MaaSize callbacks_size,
    void* controller_arg,
    MaaCustomControllerReleaseCallback release)
{
    LogFunc << VAR(callbacks) << VAR(callbacks_size);

    const auto copy_size = static_cast<size_t>(std::min<MaaSize>(sizeof(*callbacks), callbacks_size));
    if (!callbacks || !copy_size || copy_size % sizeof(callbacks->connect) != 0) {
        LogError << "Invalid custom controller callback table" << VAR(callbacks_size);
        return nullptr;
    }

    struct Instance
    {
        MaaCustomControllerCallbacks callbacks {};
        std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI> unit;
        void* arg = nullptr;
        MaaCustomControllerReleaseCallback release = nullptr;

        ~Instance()
        {
            unit.reset();
            if (release) {
                release(arg);
            }
        }
    };

    try {
        auto instance = std::make_shared<Instance>();
        std::memcpy(&instance->callbacks, callbacks, copy_size);
        instance->unit = MAA_NS::CustomControlUnitLibraryHolder::create_control_unit(&instance->callbacks, controller_arg);
        if (!instance->unit) {
            LogError << "Failed to create custom control unit";
            return nullptr;
        }

        // Recording controllers retain the unit directly, so its shared owner must also own the table and state.
        std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> unit(instance, instance->unit.get());
        auto* controller = new MAA_CTRL_NS::ControllerAgent(std::move(unit));
        instance->arg = controller_arg;
        instance->release = release;
        return controller;
    }
    catch (const std::exception& e) {
        LogError << "Failed to create custom controller" << e.what();
        return nullptr;
    }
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
