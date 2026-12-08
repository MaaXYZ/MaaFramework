/* Proposed public declarations for review. */
#pragma once

#include <MaaFramework/Instance/MaaController.h>
#include <MaaFramework/Utility/MaaBuffer.h>

#ifdef __cplusplus
extern "C" {
#endif

/* MaaFramework. Copies the Provider's connection string. Connect with MaaControllerPostConnection. */
MaaController* MaaIpcControllerCreate(const char* connection);

/* MaaToolkit. Owns the child-session connection and the bundled Provider process. */
typedef struct MaaToolkitWin32ChildSession MaaToolkitWin32ChildSession;

/* Opens the child desktop and starts bin/MaaControllerProvider.exe. Writes the connection when ready. */
MaaToolkitWin32ChildSession* MaaToolkitWin32ChildSessionStartProvider(/* out */ MaaStringBuffer* connection);

/* Stops the owned Provider and disconnects the child desktop. Applications in the session stay open. */
void MaaToolkitWin32ChildSessionDestroy(MaaToolkitWin32ChildSession* session);

#ifdef __cplusplus
}
#endif
