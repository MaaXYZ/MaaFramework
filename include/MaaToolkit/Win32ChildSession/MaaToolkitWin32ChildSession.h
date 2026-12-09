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
#ifdef __cplusplus
}
#endif
