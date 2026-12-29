// IWYU pragma: private, include <MaaToolkit/MaaToolkitAPI.h>

#pragma once

#include "../MaaToolkitDef.h"

#ifdef __cplusplus
extern "C"
{
#endif
    /** Opens the current user's RDP child desktop and starts the bundled Provider.
     * Call from a worker thread. Success writes the Provider's connection string.
     * On failure (including unsupported platforms), clears connection and returns NULL.
     */
    MAA_TOOLKIT_API MaaToolkitWin32ChildSession* MaaToolkitWin32ChildSessionStartProvider(MaaStringBuffer* connection);

    /** Stops the owned Provider and disconnects the desktop, preserving applications in the session. */
    MAA_TOOLKIT_API void MaaToolkitWin32ChildSessionDestroy(MaaToolkitWin32ChildSession* session);

    /** Logs off the current Windows child desktop, even if another application created it.
     * Call on a worker thread after Destroy. No handle is required. ALL apps close and unsaved work may be lost.
     * Returns true if the child desktop is gone or none exists.
     */
    MAA_TOOLKIT_API MaaBool MaaToolkitWin32ChildSessionLogoff(void);
#ifdef __cplusplus
}
#endif
