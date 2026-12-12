#include "MaaFramework/MaaAPI.h"

#include "MaaUtils/Logger.h"

MaaController* MaaAdbControllerCreate(const char*, const char*, MaaAdbScreencapMethod, MaaAdbInputMethod, const char*, const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController*
    MaaHarmonyOSControllerCreate(const char*, const char*, MaaHarmonyOSScreencapMethod, MaaHarmonyOSInputMethod, const char*, const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaBrowserControllerCreate(MaaBrowserConnectionMode, const char*, MaaBrowserInputMethod, const char*)
{
    LogError << "Browser controllers must be created by the host";
    return nullptr;
}

MaaBool MaaBrowserControllerFindPages(MaaController*, MaaStringBuffer*)
{
    LogError << "Browser page discovery is only available on the host";
    return false;
}

MaaBool MaaBrowserControllerSetTarget(MaaController*, const char*)
{
    LogError << "Browser page selection is only available on the host";
    return false;
}

MaaController* MaaIOSControllerCreate(const char*, MaaIOSScreencapMethod, MaaIOSConnectionMethod, const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaWin32ControllerCreate(void*, MaaWin32ScreencapMethod, MaaWin32InputMethod, MaaWin32InputMethod)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaMacOSControllerCreate(uint32_t, MaaMacOSScreencapMethod, MaaMacOSInputMethod)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaAndroidNativeControllerCreate(const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaIpcControllerCreate(const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaCustomControllerCreate(MaaCustomControllerCallbacks*, void*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaCustomControllerCreateV2(const MaaCustomControllerCallbacks*, void*, uint32_t, MaaSize)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaCustomControllerCreateFromLibrary(const char*, const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaDbgControllerCreate(const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaReplayControllerCreate(const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaRecordControllerCreate(MaaController*, const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaGamepadControllerCreate(void*, MaaGamepadType, MaaWin32ScreencapMethod)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaPlayCoverControllerCreate(const char*, const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaWlRootsControllerCreate(const char*, MaaBool)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaKWinControllerCreate(const char*, int, int, MaaBool)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

MaaController* MaaLinuxControllerCreate(const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

void MaaControllerDestroy(MaaController*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
}

MaaResource* MaaResourceCreate()
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

void MaaResourceDestroy(MaaResource*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
}

MaaTasker* MaaTaskerCreate()
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return nullptr;
}

void MaaTaskerDestroy(MaaTasker*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
}

MaaBool MaaGlobalLoadPlugin(const char*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return false;
}

MaaBool MaaGlobalGetPluginList(MaaStringListBuffer*)
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return false;
}

MaaBool MaaGlobalFlushPlugins()
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return false;
}

MaaBool MaaGlobalShutdownPlugins()
{
    LogError << "MaaAgentServer Not implement this API, Please use MaaFramework";
    return false;
}
