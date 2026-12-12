#include <iostream>

#include "LibraryHolder/ControlUnit.h"
#include "MaaControlUnit/HarmonyOSControlUnitAPI.h"

int main()
{
#ifdef WITH_ADB_CONTROLLER

    std::cout << "********** AdbControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto adb_handle = MAA_NS::AdbControlUnitLibraryHolder::create_control_unit(
        "adb",
        "127.0.0.1:5555",
        MaaAdbScreencapMethod_Default,
        MaaAdbInputMethod_Default,
        "{}",
        "./");
    if (!adb_handle) {
        std::cerr << "Failed to create adb control unit" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_HARMONYOS_CONTROLLER

    std::cout << "********** HarmonyOSControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto harmonyos_handle = MAA_NS::HarmonyOSControlUnitLibraryHolder::create_control_unit(
        "hdc",
        "offline-test-device",
        MaaHarmonyOSScreencapMethod_Default,
        MaaHarmonyOSInputMethod_Default,
        "{}",
        "");
    if (!harmonyos_handle) {
        std::cerr << "Failed to create HarmonyOS control unit" << std::endl;
        return -1;
    }
    MaaControlUnitHandle harmonyos_base = harmonyos_handle.get();
    if (dynamic_cast<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI*>(harmonyos_base) != harmonyos_handle.get()
        || !dynamic_cast<MAA_CTRL_UNIT_NS::ShellableUnit*>(harmonyos_base) || harmonyos_handle->connected()) {
        std::cerr << "Invalid HarmonyOS control unit capabilities or initial state" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_BROWSER_CONTROLLER

    auto browser = MAA_NS::BrowserControlUnitLibraryHolder::create_control_unit(
        MaaBrowserConnectionMode_Attach,
        "",
        MaaBrowserInputMethod_Mouse,
        "{}");
    if (!browser || browser->connected() || !std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::ScrollableUnit>(browser)) {
        std::cerr << "Invalid browser control unit" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_IOS_CONTROLLER

    std::cout << "********** IOSControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto ios_handle = MAA_NS::IOSControlUnitLibraryHolder::create_control_unit(
        "offline-test-device",
        MaaIOSScreencapMethod_ScreenshotService,
        MaaIOSConnectionMethod_USB,
        nullptr);
    if (!ios_handle) {
        std::cerr << "Failed to create iOS control unit" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_WIN32_CONTROLLER

    std::cout << "********** Win32ControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto win32_handle = MAA_NS::Win32ControlUnitLibraryHolder::create_control_unit(
        FindWindowA(nullptr, nullptr),
        MaaWin32ScreencapMethod_DXGI_DesktopDup,
        MaaWin32InputMethod_Seize,
        MaaWin32InputMethod_SendMessage);
    if (!win32_handle) {
        std::cerr << "Failed to create win32 control unit" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_PLAYCOVER_CONTROLLER

    std::cout << "********** PlayCoverControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto playcover_handle = MAA_NS::PlayCoverControlUnitLibraryHolder::create_control_unit("127.0.0.1:1717", "com.example.app");
    if (!playcover_handle) {
        std::cerr << "Failed to create playcover control unit" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_DBG_CONTROLLER

    std::cout << "********** DbgControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto dbg_handle = MAA_NS::DbgControlUnitLibraryHolder::create_control_unit("./");
    if (!dbg_handle) {
        std::cerr << "Failed to create dbg control unit" << std::endl;
        return -1;
    }

#endif

    // ReplayControlUnit requires a valid recording JSONL file to create successfully,
    // so it cannot be tested in this simple dlopen smoke test.

#ifdef WITH_CUSTOM_CONTROLLER

    MaaCustomControllerCallbacks callbacks = { };

    std::cout << "********** CustomControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto custom_handle = MAA_NS::CustomControlUnitLibraryHolder::create_control_unit(&callbacks, nullptr);
    if (!custom_handle) {
        std::cerr << "Failed to create custom control unit" << std::endl;
        return -1;
    }

#endif

#ifdef WITH_GAMEPAD_CONTROLLER

    std::cout << "********** GamepadControlUnitLibraryHolder::create_control_unit **********" << std::endl;
    auto gamepad_handle =
        MAA_NS::GamepadControlUnitLibraryHolder::create_control_unit(nullptr, MaaGamepadType_Xbox360, MaaWin32ScreencapMethod_None);
    if (!gamepad_handle) {
        std::cerr << "Failed to create gamepad control unit" << std::endl;
        return -1;
    }

#endif

    std::cout << "********** Done **********" << std::endl;
    return 0;
}
