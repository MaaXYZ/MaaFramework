#include "LibraryHolder/ControlUnit.h"

#include <algorithm>
#include <cstring>

#include <meojson/json.hpp>

#include "MaaControlUnit/CustomControlUnitAPI.h"
#include "MaaPlugin/MaaCustomControllerPlugin.h"
#include "MaaUtils/Logger.h"

MAA_NS_BEGIN

namespace
{
struct ControllerInstance
{
    CustomControlUnitLibraryHolder::Module library;
    MaaCustomControllerCallbacks callbacks { };
    void* arg = nullptr;
    decltype(&ReleaseCustomController) release = nullptr;
    std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI> unit;

    explicit ControllerInstance(const std::filesystem::path& path)
        : library(path)
    {
    }

    ~ControllerInstance()
    {
        unit.reset();
        if (release) {
            try {
                release(arg);
            }
            catch (...) {
                LogError << "Custom controller ReleaseCustomController threw an exception";
            }
        }
    }

    bool create(const std::filesystem::path& path, const char* config)
    {
        if (!library) {
            return false;
        }
        auto get_version = library.get_function<decltype(GetApiVersion)>("GetApiVersion");
        auto factory = library.get_function<decltype(CreateCustomController)>("CreateCustomController");
        auto release_instance = library.get_function<decltype(ReleaseCustomController)>("ReleaseCustomController");
        if (!get_version || !factory || !release_instance) {
            return false;
        }

        const auto version = get_version();
        if (version != MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION) {
            LogError << "Unsupported custom controller library ABI" << VAR(path) << VAR(version);
            return false;
        }

        MaaCustomControllerPluginInstance result { };
        if (!factory(config, &result)) {
            LogError << "Custom controller CreateCustomController failed" << VAR(path);
            return false;
        }
        arg = result.controller_arg;
        release = release_instance;

        const auto size = static_cast<size_t>(std::min<MaaSize>(sizeof(callbacks), result.callbacks_size));
        if (!result.callbacks || !size || size % sizeof(callbacks.connect) != 0) {
            LogError << "Invalid custom controller callback table" << VAR(path) << VAR(result.callbacks_size);
            return false;
        }
        std::memcpy(&callbacks, result.callbacks, size);
        unit = CustomControlUnitLibraryHolder::create_control_unit(&callbacks, arg);
        return unit != nullptr;
    }
};
} // namespace

std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI>
    CustomControlUnitLibraryHolder::create_control_unit_from_library(const std::filesystem::path& library_path, const char* config)
{
    auto parsed = json::parse(config);
    if (!parsed || !parsed->is_object()) {
        LogError << "Custom controller config must be a JSON object" << VAR(library_path);
        return nullptr;
    }

    // Keep the library mapped while an exception from its factory is being handled.
    std::shared_ptr<ControllerInstance> instance;
    try {
        instance = std::make_shared<ControllerInstance>(library_path);
        if (!instance->create(library_path, config)) {
            return nullptr;
        }
    }
    catch (const std::exception& ex) {
        LogError << "Failed to create custom controller from library" << VAR(library_path) << ex.what();
        return nullptr;
    }
    catch (...) {
        LogError << "Failed to create custom controller from library" << VAR(library_path);
        return nullptr;
    }

    // A recording controller can keep this control unit alive after the original controller is destroyed.
    return { instance, instance->unit.get() };
}

MAA_NS_END
