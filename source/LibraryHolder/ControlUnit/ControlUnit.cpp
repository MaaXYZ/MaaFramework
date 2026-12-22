#include "LibraryHolder/ControlUnit.h"

#include <filesystem>
#include <string_view>

#include "MaaUtils/ScopeLeave.hpp"

#include "MaaControlUnit/AdbControlUnitAPI.h"
#include "MaaControlUnit/AndroidNativeControlUnitAPI.h"
#include "MaaControlUnit/BrowserControlUnitAPI.h"
#include "MaaControlUnit/CustomControlUnitAPI.h"
#include "MaaControlUnit/DbgControlUnitAPI.h"
#include "MaaControlUnit/GamepadControlUnitAPI.h"
#include "MaaControlUnit/HarmonyOSControlUnitAPI.h"
#include "MaaControlUnit/IOSControlUnitAPI.h"
#include "MaaControlUnit/IpcControlUnitAPI.h"
#include "MaaControlUnit/KWinControlUnitAPI.h"
#include "MaaControlUnit/LinuxControlUnitAPI.h"
#include "MaaControlUnit/MacOSControlUnitAPI.h"
#include "MaaControlUnit/PlayCoverControlUnitAPI.h"
#include "MaaControlUnit/RecordControlUnitAPI.h"
#include "MaaControlUnit/ReplayControlUnitAPI.h"
#include "MaaControlUnit/Win32ControlUnitAPI.h"
#include "MaaControlUnit/WlRootsControlUnitAPI.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Runtime.h"

MAA_NS_BEGIN

template <typename ControlUnitT, typename GetVersionT>
bool check_version(const std::string& func_name)
{
    auto version_func = ControlUnitT::template get_function<GetVersionT>(func_name);
    if (!version_func) {
        LogError << "Failed to get function get_version";
        return false;
    }
    const std::string_view backend_version = version_func();
    const std::string_view interface_version = MaaControlUnitGetVersion();
    constexpr std::string_view framework_version = MAA_VERSION;
    LogInfo << typeid(ControlUnitT).name() << "Library version:" << backend_version;

    if (backend_version != framework_version || interface_version != framework_version) {
        LogWarn << "ControlUnit version mismatch" << VAR(backend_version) << VAR(interface_version) << VAR(framework_version);
    }
    return true;
}

std::shared_ptr<MAA_CTRL_UNIT_NS::AdbControlUnitAPI> AdbControlUnitLibraryHolder::create_control_unit(
    const char* adb_path,
    const char* adb_serial,
    MaaAdbScreencapMethod screencap_methods,
    MaaAdbInputMethod input_methods,
    const char* config,
    const char* agent_path)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<AdbControlUnitLibraryHolder, decltype(MaaAdbControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaAdbControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaAdbControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(adb_path, adb_serial, screencap_methods, input_methods, config, agent_path);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::AdbControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::Win32ControlUnitAPI> Win32ControlUnitLibraryHolder::create_control_unit(
    void* hWnd,
    MaaWin32ScreencapMethod screencap_method,
    MaaWin32InputMethod mouse_method,
    MaaWin32InputMethod keyboard_method)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<Win32ControlUnitLibraryHolder, decltype(MaaWin32ControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaWin32ControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaWin32ControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(hWnd, screencap_method, mouse_method, keyboard_method);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::Win32ControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI>
    PlayCoverControlUnitLibraryHolder::create_control_unit(const char* address, const char* uuid)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<PlayCoverControlUnitLibraryHolder, decltype(MaaPlayCoverControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaPlayCoverControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaPlayCoverControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(address, uuid);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::MacOSControlUnitAPI> MacOSControlUnitLibraryHolder::create_control_unit(
    uint32_t window_id,
    MaaMacOSScreencapMethod screencap_method,
    MaaMacOSInputMethod input_method)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<MacOSControlUnitLibraryHolder, decltype(MaaMacOSControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaMacOSControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaMacOSControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(window_id, screencap_method, input_method);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::MacOSControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI> LinuxControlUnitLibraryHolder::create_control_unit(const char* config_json)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<LinuxControlUnitLibraryHolder, decltype(MaaLinuxControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaLinuxControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaLinuxControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(config_json);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

bool BrowserControlUnitLibraryHolder::load_backend_library()
{
    return load_library(library_dir() / libname_)
           && check_version<BrowserControlUnitLibraryHolder, decltype(MaaBrowserControlUnitGetVersion)>("MaaBrowserControlUnitGetVersion");
}

std::shared_ptr<MAA_CTRL_UNIT_NS::BrowserControlUnitAPI> BrowserControlUnitLibraryHolder::create_control_unit(
    const char* target_id,
    const MaaBrowserConnection* connection,
    MaaBrowserInputMethod input_method)
{
    if (!load_backend_library()) {
        return nullptr;
    }
    auto create = get_function<decltype(MaaBrowserControlUnitCreate)>("MaaBrowserControlUnitCreate");
    auto destroy = get_function<decltype(MaaBrowserControlUnitDestroy)>("MaaBrowserControlUnitDestroy");
    if (!create || !destroy) {
        return nullptr;
    }
    auto* unit = create(target_id, connection, input_method);
    if (!unit) {
        return nullptr;
    }
    return { unit, destroy };
}

bool BrowserControlUnitLibraryHolder::find_pages(const MaaBrowserConnection* connection, MaaBrowserPageCallback callback, void* arg)
{
    if (!load_backend_library()) {
        return false;
    }
    OnScopeLeave([] { unload_library(); });
    auto find = get_function<decltype(MaaBrowserControlUnitFindPages)>("MaaBrowserControlUnitFindPages");
    return find && find(connection, callback, arg);
}

bool IOSControlUnitLibraryHolder::load_backend_library()
{
#ifdef _WIN32
    // LoadLibrary does not search an absolute plugin's directory for imports.
    // Python/GUI hosts may keep the framework outside their executable directory.
    static std::mutex mutex;
    static boost::dll::shared_library client;
    std::lock_guard lock(mutex);
    if (!client.is_loaded()) {
        boost::dll::fs::error_code ec;
        client.load(
            library_dir() / MAA_NS::path("xdb_client"),
            ec,
            boost::dll::load_mode::append_decorations | boost::dll::load_mode::load_with_altered_search_path);
        if (ec) {
            LogError << "Failed to load xdb client" << VAR(library_dir()) << VAR(ec.message());
            return false;
        }
    }
#endif
    return load_library(library_dir() / libname_);
}

MAA_CTRL_UNIT_NS::IOSDeviceAPI* IOSControlUnitLibraryHolder::device_api()
{
    static std::mutex mutex;
    static MAA_CTRL_UNIT_NS::IOSDeviceAPI* instance = nullptr;
    std::lock_guard lock(mutex);
    if (instance) {
        return instance;
    }
    if (!load_backend_library()) {
        return nullptr;
    }
    bool retained = false;
    OnScopeLeave([&]() {
        if (!retained) {
            unload_library();
        }
    });
    if (!check_version<IOSControlUnitLibraryHolder, decltype(MaaIOSControlUnitGetVersion)>(version_func_name_)) {
        return nullptr;
    }
    const auto getter = get_function<decltype(MaaIOSControlUnitGetDeviceAPI)>("MaaIOSControlUnitGetDeviceAPI");
    if (!getter) {
        return nullptr;
    }
    auto* api = getter();
    if (!api) {
        return nullptr;
    }
    // Hostname resolution can outlive a cancelled request. Keep a successful
    // backend loaded until process shutdown instead of unloading its worker code.
    retained = true;
    instance = api;
    return instance;
}

std::shared_ptr<MAA_CTRL_UNIT_NS::IOSControlUnitAPI> IOSControlUnitLibraryHolder::create_control_unit(
    const char* udid,
    MaaIOSScreencapMethod screencap_methods,
    MaaIOSConnectionMethod connection_method,
    const char* config_json)
{
    if (!load_backend_library()) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<IOSControlUnitLibraryHolder, decltype(MaaIOSControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaIOSControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaIOSControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(udid, screencap_methods, connection_method, config_json);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::IOSControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI> HarmonyOSControlUnitLibraryHolder::create_control_unit(
    const char* hdc_path,
    const char* hdc_serial,
    MaaHarmonyOSScreencapMethod screencap_methods,
    MaaHarmonyOSInputMethod input_methods,
    const char* config,
    const char* agent_path)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    if (!check_version<HarmonyOSControlUnitLibraryHolder, decltype(MaaHarmonyOSControlUnitGetVersion)>(version_func_name_)) {
        LogError << "Failed to get function get_version";
        return nullptr;
    }

    auto create_control_unit_func = get_function<decltype(MaaHarmonyOSControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaHarmonyOSControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(hdc_path, hdc_serial, screencap_methods, input_methods, config, agent_path);
    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

bool HarmonyOSControlUnitLibraryHolder::try_connect_target(
    const std::shared_ptr<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI>& unit,
    const char* serial,
    int64_t timeout_ms)
{
    if (!unit || !serial || timeout_ms <= 0) {
        return false;
    }
    auto try_connect_unit_func = get_function<decltype(MaaHarmonyOSControlUnitTryConnectTarget)>("MaaHarmonyOSControlUnitTryConnectTarget");
    if (!try_connect_unit_func) {
        return false;
    }
    return try_connect_unit_func(unit.get(), serial, timeout_ms) != 0;
}

std::shared_ptr<MAA_CTRL_UNIT_NS::AndroidNativeControlUnitAPI>
    AndroidNativeControlUnitLibraryHolder::create_control_unit(const char* config_json)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<AndroidNativeControlUnitLibraryHolder, decltype(MaaAndroidNativeControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaAndroidNativeControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaAndroidNativeControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(config_json);
    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::AndroidNativeControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::GamepadControlUnitAPI>
    GamepadControlUnitLibraryHolder::create_control_unit(void* hWnd, MaaGamepadType gamepad_type, MaaWin32ScreencapMethod screencap_method)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<GamepadControlUnitLibraryHolder, decltype(MaaGamepadControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaGamepadControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaGamepadControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(hWnd, gamepad_type, screencap_method);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::GamepadControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI>
    CustomControlUnitLibraryHolder::create_control_unit(MaaCustomControllerCallbacks* controller, void* controller_arg)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<CustomControlUnitLibraryHolder, decltype(MaaCustomControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaCustomControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaCustomControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(controller, controller_arg);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> IpcControlUnitLibraryHolder::create_control_unit(const char* connection)
{
    if (!load_library(library_dir() / libname_)) {
        return nullptr;
    }
    auto create = get_function<decltype(MaaIpcControlUnitCreate)>(create_func_name_);
    auto destroy = get_function<decltype(MaaIpcControlUnitDestroy)>(destroy_func_name_);
    if (!check_version<IpcControlUnitLibraryHolder, decltype(MaaIpcControlUnitGetVersion)>(version_func_name_) || !create || !destroy) {
        unload_library();
        return nullptr;
    }
    auto* unit = create(connection);
    if (!unit) {
        unload_library();
        return nullptr;
    }
    return { unit, [destroy](MaaControlUnitHandle handle) {
                destroy(handle);
                unload_library();
            } };
}

std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> DbgControlUnitLibraryHolder::create_control_unit(const char* read_path)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<DbgControlUnitLibraryHolder, decltype(MaaDbgControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaDbgControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaDbgControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(read_path);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::FullControlUnitAPI>
    RecordControlUnitLibraryHolder::create_control_unit(std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> inner, const char* recording_path)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<RecordControlUnitLibraryHolder, decltype(MaaRecordControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaRecordControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaRecordControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(&inner, recording_path);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::FullControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::FullControlUnitAPI> ReplayControlUnitLibraryHolder::create_control_unit(const char* recording_path)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<ReplayControlUnitLibraryHolder, decltype(MaaReplayControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaReplayControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaReplayControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(recording_path);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::FullControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>
    WlRootsControlUnitLibraryHolder::create_control_unit(const char* wlr_socket_path, MaaBool use_win32_vk_code)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<WlRootsControlUnitLibraryHolder, decltype(MaaWlRootsControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaWlRootsControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaWlRootsControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(wlr_socket_path, use_win32_vk_code);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>
    KWinControlUnitLibraryHolder::create_control_unit(const char* device_node, int screen_width, int screen_height, bool use_win32_vk_code)
{
    if (!load_library(library_dir() / libname_)) {
        LogError << "Failed to load library" << VAR(library_dir()) << VAR(libname_);
        return nullptr;
    }

    check_version<KWinControlUnitLibraryHolder, decltype(MaaKWinControlUnitGetVersion)>(version_func_name_);

    auto create_control_unit_func = get_function<decltype(MaaKWinControlUnitCreate)>(create_func_name_);
    if (!create_control_unit_func) {
        LogError << "Failed to get function create_control_unit";
        return nullptr;
    }

    auto destroy_control_unit_func = get_function<decltype(MaaKWinControlUnitDestroy)>(destroy_func_name_);
    if (!destroy_control_unit_func) {
        LogError << "Failed to get function destroy_control_unit";
        return nullptr;
    }

    auto control_unit_handle = create_control_unit_func(device_node, screen_width, screen_height, use_win32_vk_code);

    if (!control_unit_handle) {
        LogError << "Failed to create control unit";
        return nullptr;
    }

    return std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>(control_unit_handle, destroy_control_unit_func);
}

MAA_NS_END
