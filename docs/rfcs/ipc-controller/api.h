/* RFC declarations for API review. Proposed SDK modules are named below. */
#pragma once

#include <MaaFramework/Instance/MaaController.h>
#include <MaaFramework/Instance/MaaCustomController.h>
#include <MaaFramework/Utility/MaaBuffer.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MaaFramework. The listener binds before returning. The caller owns the returned controller. */
MaaController* MaaIpcControllerCreate(const char* connection_json, /* out */ MaaStringBuffer* peer_connection);

/* MaaControllerProvider. One handle serves one controller connection at a time. */
typedef struct MaaControllerProvider MaaControllerProvider;

MaaControllerProvider* MaaControllerProviderCreate(
    const MaaCustomControllerCallbacks* callbacks,
    void* controller_arg,
    uint32_t callbacks_abi_version,
    MaaSize callbacks_size);

/* Optional BindTarget support for the C callback table. Arguments are borrowed for this call. */
typedef MaaBool(MAA_CALL* MaaControllerProviderIsCancelledCallback)(void* cancel_arg);
typedef MaaBool(MAA_CALL* MaaControllerProviderBindTargetCallback)(
    const char* target_json,
    MaaControllerProviderIsCancelledCallback is_cancelled,
    void* cancel_arg,
    void* controller_arg);
MaaBool MaaControllerProviderSetBindTargetCallback(
    MaaControllerProvider* provider, MaaControllerProviderBindTargetCallback callback);

/* Start returns when the endpoint is prepared. A listener writes its peer descriptor immediately. */
MaaBool MaaControllerProviderStart(
    MaaControllerProvider* provider, const char* connection_json, /* out */ MaaStringBuffer* peer_connection);
void MaaControllerProviderRequestStop(MaaControllerProvider* provider);
MaaStatus MaaControllerProviderJoin(MaaControllerProvider* provider);
void MaaControllerProviderDestroy(MaaControllerProvider* provider);

/* MaaToolkit on Windows. owner_hwnd is an optional owner for the Toolkit preview window. */
typedef struct MaaToolkitWin32ChildSession MaaToolkitWin32ChildSession;

MaaToolkitWin32ChildSession* MaaToolkitWin32ChildSessionCreate(void* owner_hwnd);
MaaBool MaaToolkitWin32ChildSessionGetInfo(const MaaToolkitWin32ChildSession* session, /* out */ MaaStringBuffer* info);
MaaId MaaToolkitWin32ChildSessionPostEnable(MaaToolkitWin32ChildSession* session);
MaaId MaaToolkitWin32ChildSessionPostOpen(MaaToolkitWin32ChildSession* session, const char* resume_key);
MaaId MaaToolkitWin32ChildSessionPostLaunch(MaaToolkitWin32ChildSession* session, const char* process_json);
MaaBool MaaToolkitWin32ChildSessionSetPreviewVisible(MaaToolkitWin32ChildSession* session, MaaBool visible);
MaaId MaaToolkitWin32ChildSessionPostLogoff(MaaToolkitWin32ChildSession* session);
MaaStatus MaaToolkitWin32ChildSessionStatus(const MaaToolkitWin32ChildSession* session, MaaId operation);
MaaStatus MaaToolkitWin32ChildSessionWait(const MaaToolkitWin32ChildSession* session, MaaId operation);
MaaBool MaaToolkitWin32ChildSessionRequestCancel(MaaToolkitWin32ChildSession* session, MaaId operation);
void MaaToolkitWin32ChildSessionDestroy(MaaToolkitWin32ChildSession* session);

#ifdef __cplusplus
}
#endif
