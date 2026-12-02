#pragma once

#include <MaaFramework/MaaDef.h>

#include "MaaPluginPort.h"

#define MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION 1u

#ifdef __cplusplus
extern "C"
{
#endif

    /// Build the library with MAA_PLUGIN_EXPORTS and return MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION.
    MAA_PLUGIN_API uint32_t GetApiVersion(void);

    /**
     * Create an independent, disconnected controller using the host's MaaFramework runtime.
     * The UTF-8 JSON object string is borrowed for this call. Transfer the returned MaaController
     * to the caller, which will use MaaControllerDestroy. Return NULL on failure.
     * Both exports may be called concurrently and must not throw across the C ABI.
     */
    MAA_PLUGIN_API MaaController* CreateCustomController(const char* config_json);

#ifdef __cplusplus
}
#endif
