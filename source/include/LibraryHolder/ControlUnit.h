#pragma once

#include <memory>

#include "MaaFramework/Instance/MaaCustomController.h"
#include "MaaUtils/LibraryHolder.h"
#include "MaaUtils/Platform.h"

#include "Common/Conf.h"
#include "LibraryHolder/BrowserPage.h"

MAA_CTRL_UNIT_NS_BEGIN
class ControlUnitAPI;
class AdbControlUnitAPI;
class Win32ControlUnitAPI;
class MacOSControlUnitAPI;
class LinuxControlUnitAPI;
class BrowserControlUnitAPI;
class IOSControlUnitAPI;
class IOSDeviceAPI;
class HarmonyOSControlUnitAPI;
class AndroidNativeControlUnitAPI;
class GamepadControlUnitAPI;
class CustomControlUnitAPI;
class FullControlUnitAPI;
class WlRootsControlUnitAPI;
class KWinControlUnitAPI;
MAA_CTRL_UNIT_NS_END

MAA_NS_BEGIN

class AdbControlUnitLibraryHolder : public LibraryHolder<AdbControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::AdbControlUnitAPI> create_control_unit(
        const char* adb_path,
        const char* adb_serial,
        MaaAdbScreencapMethod screencap_methods,
        MaaAdbInputMethod input_methods,
        const char* config,
        const char* agent_path);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaAdbControlUnit");
    inline static const std::string version_func_name_ = "MaaAdbControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaAdbControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaAdbControlUnitDestroy";
};

class Win32ControlUnitLibraryHolder : public LibraryHolder<Win32ControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::Win32ControlUnitAPI> create_control_unit(
        void* hWnd,
        MaaWin32ScreencapMethod screencap_method,
        MaaWin32InputMethod mouse_method,
        MaaWin32InputMethod keyboard_method);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaWin32ControlUnit");
    inline static const std::string version_func_name_ = "MaaWin32ControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaWin32ControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaWin32ControlUnitDestroy";
};

class PlayCoverControlUnitLibraryHolder : public LibraryHolder<PlayCoverControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> create_control_unit(const char* address, const char* uuid);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaPlayCoverControlUnit");
    inline static const std::string version_func_name_ = "MaaPlayCoverControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaPlayCoverControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaPlayCoverControlUnitDestroy";
};

class MacOSControlUnitLibraryHolder : public LibraryHolder<MacOSControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::MacOSControlUnitAPI>
        create_control_unit(uint32_t window_id, MaaMacOSScreencapMethod screencap_method, MaaMacOSInputMethod input_method);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaMacOSControlUnit");
    inline static const std::string version_func_name_ = "MaaMacOSControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaMacOSControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaMacOSControlUnitDestroy";
};

class LinuxControlUnitLibraryHolder : public LibraryHolder<LinuxControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI> create_control_unit(const char* config_json);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaLinuxControlUnit");
    inline static const std::string version_func_name_ = "MaaLinuxControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaLinuxControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaLinuxControlUnitDestroy";
};

class BrowserControlUnitLibraryHolder : public LibraryHolder<BrowserControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::BrowserControlUnitAPI>
        create_control_unit(const char* target_id, const MaaBrowserConnection* connection, MaaBrowserInputMethod input_method);

    static bool find_pages(const MaaBrowserConnection* connection, MaaBrowserPageCallback callback, void* arg);

private:
    static bool load_backend_library();
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaBrowserControlUnit");
};

class IOSControlUnitLibraryHolder : public LibraryHolder<IOSControlUnitLibraryHolder>
{
public:
    static MAA_CTRL_UNIT_NS::IOSDeviceAPI* device_api();

    static std::shared_ptr<MAA_CTRL_UNIT_NS::IOSControlUnitAPI> create_control_unit(
        const char* udid,
        MaaIOSScreencapMethod screencap_methods,
        MaaIOSConnectionMethod connection_method,
        const char* config_json);

private:
    static bool load_backend_library();

    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaIOSControlUnit");
    inline static const std::string version_func_name_ = "MaaIOSControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaIOSControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaIOSControlUnitDestroy";
};

class HarmonyOSControlUnitLibraryHolder : public LibraryHolder<HarmonyOSControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI> create_control_unit(
        const char* hdc_path,
        const char* hdc_serial,
        MaaHarmonyOSScreencapMethod screencap_methods,
        MaaHarmonyOSInputMethod input_methods,
        const char* config,
        const char* agent_path);
    static bool
        try_connect_target(const std::shared_ptr<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI>& unit, const char* serial, int64_t timeout_ms);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaHarmonyOSControlUnit");
    inline static const std::string version_func_name_ = "MaaHarmonyOSControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaHarmonyOSControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaHarmonyOSControlUnitDestroy";
};

class AndroidNativeControlUnitLibraryHolder : public LibraryHolder<AndroidNativeControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::AndroidNativeControlUnitAPI> create_control_unit(const char* config_json);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaAndroidNativeControlUnit");
    inline static const std::string version_func_name_ = "MaaAndroidNativeControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaAndroidNativeControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaAndroidNativeControlUnitDestroy";
};

class GamepadControlUnitLibraryHolder : public LibraryHolder<GamepadControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::GamepadControlUnitAPI>
        create_control_unit(void* hWnd, MaaGamepadType gamepad_type, MaaWin32ScreencapMethod screencap_method);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaGamepadControlUnit");
    inline static const std::string version_func_name_ = "MaaGamepadControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaGamepadControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaGamepadControlUnitDestroy";
};

class CustomControlUnitLibraryHolder : public LibraryHolder<CustomControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI>
        create_control_unit(MaaCustomControllerCallbacks* controller, void* controller_arg);
    static std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI>
        create_control_unit(const MaaCustomControllerCallbacks* controller, void* controller_arg, MaaSize struct_size);
    static std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI>
        create_control_unit_from_library(const std::filesystem::path& library_path, const char* config);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaCustomControlUnit");
    inline static const std::string version_func_name_ = "MaaCustomControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaCustomControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaCustomControlUnitDestroy";
};

class IpcControlUnitLibraryHolder : public LibraryHolder<IpcControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> create_control_unit(const char* connection);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaIpcControlUnit");
    inline static const std::string version_func_name_ = "MaaIpcControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaIpcControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaIpcControlUnitDestroy";
};

class DbgControlUnitLibraryHolder : public LibraryHolder<DbgControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> create_control_unit(const char* read_path);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaDbgControlUnit");
    inline static const std::string version_func_name_ = "MaaDbgControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaDbgControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaDbgControlUnitDestroy";
};

class RecordControlUnitLibraryHolder : public LibraryHolder<RecordControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::FullControlUnitAPI>
        create_control_unit(std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> inner, const char* recording_path);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaRecordControlUnit");
    inline static const std::string version_func_name_ = "MaaRecordControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaRecordControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaRecordControlUnitDestroy";
};

class ReplayControlUnitLibraryHolder : public LibraryHolder<ReplayControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::FullControlUnitAPI> create_control_unit(const char* recording_path);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaReplayControlUnit");
    inline static const std::string version_func_name_ = "MaaReplayControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaReplayControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaReplayControlUnitDestroy";
};

class WlRootsControlUnitLibraryHolder : public LibraryHolder<WlRootsControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>
        create_control_unit(const char* wlr_socket_path, MaaBool use_win32_vk_code);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaWlRootsControlUnit");
    inline static const std::string version_func_name_ = "MaaWlRootsControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaWlRootsControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaWlRootsControlUnitDestroy";
};

class KWinControlUnitLibraryHolder : public LibraryHolder<KWinControlUnitLibraryHolder>
{
public:
    static std::shared_ptr<MAA_CTRL_UNIT_NS::LinuxControlUnitAPI>
        create_control_unit(const char* device_node, int screen_width, int screen_height, bool use_win32_vk_code);

private:
    inline static const std::filesystem::path libname_ = MAA_NS::path("MaaKWinControlUnit");
    inline static const std::string version_func_name_ = "MaaKWinControlUnitGetVersion";
    inline static const std::string create_func_name_ = "MaaKWinControlUnitCreate";
    inline static const std::string destroy_func_name_ = "MaaKWinControlUnitDestroy";
};

MAA_NS_END
