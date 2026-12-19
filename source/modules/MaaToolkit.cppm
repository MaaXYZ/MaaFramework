module;

#include <MaaToolkit/MaaToolkitAPI.h>

export module maa.toolkit;

import maa.core;

// MaaToolkitDef.h

export using ::MaaToolkitAdbDevice;
export using ::MaaToolkitAdbDeviceList;
export using ::MaaToolkitHarmonyOSDevice;
export using ::MaaToolkitHarmonyOSDeviceList;
export using ::MaaToolkitDesktopWindow;
export using ::MaaToolkitDesktopWindowList;
export using ::MaaToolkitGamescopeInstance;
export using ::MaaToolkitGamescopeInstanceList;
export using ::MaaToolkitPortalHelper;
export using ::MaaToolkitWin32ChildSession;

// AdbDevice/MaaToolkitAdbDevice.h

export using ::MaaToolkitAdbDeviceListCreate;
export using ::MaaToolkitAdbDeviceListDestroy;
export using ::MaaToolkitAdbDeviceFind;
export using ::MaaToolkitAdbDeviceFindSpecified;
export using ::MaaToolkitAdbDeviceListSize;
export using ::MaaToolkitAdbDeviceListAt;
export using ::MaaToolkitAdbDeviceGetName;
export using ::MaaToolkitAdbDeviceGetAdbPath;
export using ::MaaToolkitAdbDeviceGetAddress;
export using ::MaaToolkitAdbDeviceGetScreencapMethods;
export using ::MaaToolkitAdbDeviceGetInputMethods;
export using ::MaaToolkitAdbDeviceGetConfig;

// HarmonyOSDevice/MaaToolkitHarmonyOSDevice.h

export using ::MaaToolkitHarmonyOSDeviceListCreate;
export using ::MaaToolkitHarmonyOSDeviceListDestroy;
export using ::MaaToolkitHarmonyOSDeviceFind;
export using ::MaaToolkitHarmonyOSDeviceFindSpecified;
export using ::MaaToolkitHarmonyOSDeviceListSize;
export using ::MaaToolkitHarmonyOSDeviceListAt;
export using ::MaaToolkitHarmonyOSDeviceGetName;
export using ::MaaToolkitHarmonyOSDeviceGetHdcPath;
export using ::MaaToolkitHarmonyOSDeviceGetHdcSerial;
export using ::MaaToolkitHarmonyOSDeviceGetScreencapMethods;
export using ::MaaToolkitHarmonyOSDeviceGetInputMethods;
export using ::MaaToolkitHarmonyOSDeviceGetConfig;

// IOSDevice/MaaToolkitIOSDevice.h

export using ::MaaToolkitIOSDevice;
export using ::MaaToolkitIOSDeviceList;
export using ::MaaToolkitIOSDeviceCancelCallback;
export using ::MaaToolkitIOSDeviceListCreate;
export using ::MaaToolkitIOSDeviceListDestroy;
export using ::MaaToolkitIOSDeviceFind;
export using ::MaaToolkitIOSDeviceFindWithOptions;
export using ::MaaToolkitIOSDeviceListSize;
export using ::MaaToolkitIOSDeviceListAt;
export using ::MaaToolkitIOSDeviceGetName;
export using ::MaaToolkitIOSDeviceGetUdid;
export using ::MaaToolkitIOSDeviceGetState;
export using ::MaaToolkitIOSDeviceGetConnections;
export using ::MaaToolkitIOSDeviceGetScreencapMethods;
export using ::MaaToolkitIOSDeviceListGetWarnings;

// Config/MaaToolkitConfig.h

export using ::MaaToolkitConfigInitOption;

// BrowserPage/MaaToolkitBrowserPage.h

export using ::MaaToolkitBrowserPage;
export using ::MaaToolkitBrowserPageList;
export using ::MaaToolkitBrowserPageListCreate;
export using ::MaaToolkitBrowserPageListDestroy;
export using ::MaaToolkitBrowserPageFindAll;
export using ::MaaToolkitBrowserPageListSize;
export using ::MaaToolkitBrowserPageListAt;
export using ::MaaToolkitBrowserPageGetTargetId;
export using ::MaaToolkitBrowserPageGetTitle;
export using ::MaaToolkitBrowserPageGetUrl;

// DesktopWindow/MaaToolkitDesktopWindow.h

export using ::MaaToolkitDesktopWindowListCreate;
export using ::MaaToolkitDesktopWindowListDestroy;
export using ::MaaToolkitDesktopWindowFindAll;
export using ::MaaToolkitDesktopWindowListSize;
export using ::MaaToolkitDesktopWindowListAt;
export using ::MaaToolkitDesktopWindowGetHandle;
export using ::MaaToolkitDesktopWindowGetClassName;
export using ::MaaToolkitDesktopWindowGetWindowName;

// Win32ChildSession/MaaToolkitWin32ChildSession.h

export using ::MaaToolkitWin32ChildSessionStartProvider;
export using ::MaaToolkitWin32ChildSessionLogoff;
export using ::MaaToolkitWin32ChildSessionDestroy;

// Gamescope/MaaToolkitGamescope.h

export using ::MaaToolkitGamescopeInstanceListCreate;
export using ::MaaToolkitGamescopeInstanceListDestroy;
export using ::MaaToolkitGamescopeInstanceFindAll;
export using ::MaaToolkitGamescopeInstanceListSize;
export using ::MaaToolkitGamescopeInstanceListAt;
export using ::MaaToolkitGamescopeInstanceGetDisplayNo;
export using ::MaaToolkitGamescopeInstanceGetPipeWireNodeId;
export using ::MaaToolkitGamescopeInstanceGetEisSocketPath;

// Portal/MaaToolkitPortal.h

export using ::MaaToolkitPortalHelperCreate;
export using ::MaaToolkitPortalHelperDestroy;
export using ::MaaToolkitPortalHelperOpenStream;
export using ::MaaToolkitPortalHelperGetPersist;
export using ::MaaToolkitPortalHelperSetPersist;
export using ::MaaToolkitPortalHelperGetPipeWireFD;
export using ::MaaToolkitPortalHelperGetPipeWireNodeID;
export using ::MaaToolkitPortalHelperGetRestoreToken;
export using ::MaaToolkitPortalHelperSetRestoreToken;

// MacOS/MaaToolkitMacOSPermission.h

export using ::MaaToolkitMacOSCheckPermission;
export using ::MaaToolkitMacOSRequestPermission;
export using ::MaaToolkitMacOSRevealPermissionSettings;
