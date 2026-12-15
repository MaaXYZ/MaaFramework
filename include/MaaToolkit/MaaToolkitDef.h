#pragma once

#include "MaaFramework/MaaDef.h" // IWYU pragma: export

typedef struct MaaToolkitIOSDevice MaaToolkitIOSDevice;
typedef struct MaaToolkitIOSDeviceList MaaToolkitIOSDeviceList;

typedef struct MaaToolkitAdbDevice MaaToolkitAdbDevice;
typedef struct MaaToolkitAdbDeviceList MaaToolkitAdbDeviceList;

typedef struct MaaToolkitBrowserPage MaaToolkitBrowserPage;
typedef struct MaaToolkitBrowserPageList MaaToolkitBrowserPageList;

typedef struct MaaToolkitHarmonyOSDevice MaaToolkitHarmonyOSDevice;
typedef struct MaaToolkitHarmonyOSDeviceList MaaToolkitHarmonyOSDeviceList;

typedef struct MaaToolkitDesktopWindow MaaToolkitDesktopWindow;
typedef struct MaaToolkitDesktopWindowList MaaToolkitDesktopWindowList;

typedef struct MaaToolkitWin32ChildSession MaaToolkitWin32ChildSession;

typedef struct MaaToolkitPortalHelper MaaToolkitPortalHelper;

typedef struct MaaToolkitGamescopeInstance MaaToolkitGamescopeInstance;
typedef struct MaaToolkitGamescopeInstanceList MaaToolkitGamescopeInstanceList;

enum MaaMacOSPermissionEnum
{
    MaaMacOSPermissionScreenCapture = 1,
    MaaMacOSPermissionAccessibility = 2
};

typedef int32_t MaaMacOSPermission;
