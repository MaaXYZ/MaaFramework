#include "MaaControlUnit/ControlUnitAPI.h"
#include "MaaControlUnit/IOSDeviceAPI.h"

const char* MaaControlUnitGetVersion()
{
    return MAA_VERSION;
}

MAA_CTRL_UNIT_NS_BEGIN

ControlUnitAPI::~ControlUnitAPI() = default;
InputTimingUnit::~InputTimingUnit() = default;
BindableUnit::~BindableUnit() = default;
ScrollableUnit::~ScrollableUnit() = default;
RelativeMovableUnit::~RelativeMovableUnit() = default;
ShellableUnit::~ShellableUnit() = default;

AdbControlUnitAPI::~AdbControlUnitAPI() = default;
Win32ControlUnitAPI::~Win32ControlUnitAPI() = default;
MacOSControlUnitAPI::~MacOSControlUnitAPI() = default;
LinuxControlUnitAPI::~LinuxControlUnitAPI() = default;
BrowserControlUnitAPI::~BrowserControlUnitAPI() = default;
IOSControlUnitAPI::~IOSControlUnitAPI() = default;
IOSDeviceAPI::~IOSDeviceAPI() = default;
HarmonyOSControlUnitAPI::~HarmonyOSControlUnitAPI() = default;
AndroidNativeControlUnitAPI::~AndroidNativeControlUnitAPI() = default;
GamepadControlUnitAPI::~GamepadControlUnitAPI() = default;
CustomControlUnitAPI::~CustomControlUnitAPI() = default;
WlRootsControlUnitAPI::~WlRootsControlUnitAPI() = default;
KWinControlUnitAPI::~KWinControlUnitAPI() = default;
FullControlUnitAPI::~FullControlUnitAPI() = default;

MAA_CTRL_UNIT_NS_END
