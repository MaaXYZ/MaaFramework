#pragma once

#include <MaaFramework/Instance/MaaController.h>
#include <MaaFramework/Instance/MaaCustomController.h>

#include "MaaPluginPort.h"

#define MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION 1u

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct MaaCustomControllerPluginInstance
    {
        const MaaCustomControllerCallbacks* callbacks;
        MaaSize callbacks_size;
        void* controller_arg;
    } MaaCustomControllerPluginInstance;

    /// Build with MAA_PLUGIN_EXPORTS. All three exports must support concurrent calls and must not throw.
    /// Return MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION.
    MAA_PLUGIN_API uint32_t GetApiVersion(void);

    /**
     * Fill the zero-initialized output with a callback table, sizeof(*callbacks), and per-instance state.
     * The host copies the table after this call returns. Use static storage or keep the table in the
     * instance. The UTF-8 JSON configuration is valid for this call.
     * Return true to transfer the instance to the host. On failure, clean up any partial state and return false.
     */
    MAA_PLUGIN_API MaaBool CreateCustomController(const char* config_json, MaaCustomControllerPluginInstance* instance);

    /**
     * Called exactly once for every successful CreateCustomController, including when the host cannot
     * create a controller from the result. controller_arg may be NULL. Stateless providers implement a no-op.
     */
    MAA_PLUGIN_API void ReleaseCustomController(void* controller_arg);

#ifdef __cplusplus
}
#endif
