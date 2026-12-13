#include <MaaPlugin/MaaCustomControllerPlugin.h>
#include <stdlib.h>

uint32_t GetApiVersion(void)
{
    return MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION;
}

#ifdef TEST_MISSING_RELEASE
MaaBool CreateCustomController(const char* config_json, MaaCustomControllerPluginInstance* instance)
{
    // The host must reject the incomplete ABI before invoking the factory.
    (void)config_json;
    (void)instance;
    abort();
}
#else
void ReleaseCustomController(void* controller_arg)
{
    (void)controller_arg;
}
#endif

#ifdef TEST_INHERITED_FACTORY
// Keep a dependency with a valid factory in the loader's search scope.
MAA_PLUGIN_API MaaBool UseDependencyFactory(const char* config_json, MaaCustomControllerPluginInstance* instance)
{
    return CreateCustomController(config_json, instance);
}
#endif
