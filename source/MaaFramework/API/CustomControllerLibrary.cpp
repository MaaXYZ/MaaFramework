#include "MaaFramework/Instance/MaaController.h"

#include <algorithm>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>

#define BOOST_DLL_USE_STD_FS 1
#ifndef _WIN32
#include <boost/dll/runtime_symbol_info.hpp>
#endif
#include <boost/dll/shared_library.hpp>
#include <meojson/json.hpp>

#include "Controller/ControllerAgent.h"
#include "LibraryHolder/ControlUnit.h"
#include "MaaPlugin/MaaCustomControllerPlugin.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

namespace
{
struct ControllerLibrary
{
    boost::dll::shared_library module;
    decltype(&CreateCustomController) create;
    decltype(&ReleaseCustomController) release;
};

struct LibraryCache
{
    std::mutex mutex;
    std::map<std::filesystem::path, ControllerLibrary> libraries;
};

const ControllerLibrary* load_library(const std::filesystem::path& path)
{
    // Controller callbacks and release hooks can run during static destruction.
    // Keep validated libraries loaded for the lifetime of the process.
    static auto* const cache = new LibraryCache;
    {
        std::scoped_lock lock(cache->mutex);
        if (auto it = cache->libraries.find(path); it != cache->libraries.end()) {
            return &it->second;
        }
    }

    boost::dll::shared_library module(path, boost::dll::load_mode::rtld_now | boost::dll::load_mode::load_with_altered_search_path);
    if (!module.has("GetApiVersion") || !module.has("CreateCustomController") || !module.has("ReleaseCustomController")) {
        LogError << "Custom controller library must export GetApiVersion, CreateCustomController and ReleaseCustomController" << VAR(path);
        return nullptr;
    }

    auto get_version = &module.get<decltype(GetApiVersion)>("GetApiVersion");
    auto create = &module.get<decltype(CreateCustomController)>("CreateCustomController");
    auto release = &module.get<decltype(ReleaseCustomController)>("ReleaseCustomController");
#ifndef _WIN32
    // dlsym also searches dependencies. Verify every export before calling into the plugin.
    if (!std::filesystem::equivalent(path, boost::dll::symbol_location_ptr(get_version))
        || !std::filesystem::equivalent(path, boost::dll::symbol_location_ptr(create))
        || !std::filesystem::equivalent(path, boost::dll::symbol_location_ptr(release))) {
        LogError << "Custom controller ABI exports must be defined by the specified library" << VAR(path);
        return nullptr;
    }
#endif

    uint32_t version = 0;
    try {
        version = get_version();
    }
    catch (...) {
        // Dispose of a plugin-defined exception while the module is still mapped.
        LogError << "Custom controller GetApiVersion threw an exception" << VAR(path);
        return nullptr;
    }
    if (version != MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION) {
        LogError << "Unsupported custom controller library ABI" << VAR(path) << VAR(version) << MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION;
        return nullptr;
    }

    // A concurrent load can win the race. Release the extra loader reference
    // after unlocking because library initialization and teardown can run plugin code.
    std::scoped_lock lock(cache->mutex);
    return &cache->libraries.try_emplace(path, std::move(module), create, release).first->second;
}

struct ControllerInstance
{
    MaaCustomControllerCallbacks callbacks {};
    std::shared_ptr<MAA_CTRL_UNIT_NS::CustomControlUnitAPI> unit;
    void* arg = nullptr;
    decltype(&ReleaseCustomController) release = nullptr;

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
};

MaaController* create_controller(const ControllerLibrary& library, const char* config, const std::filesystem::path& path)
{
    auto instance = std::make_shared<ControllerInstance>();
    MaaCustomControllerPluginInstance result {};
    if (!library.create(config, &result)) {
        LogError << "Custom controller CreateCustomController failed" << VAR(path);
        return nullptr;
    }
    instance->arg = result.controller_arg;
    instance->release = library.release;

    const auto copy_size = static_cast<size_t>(std::min<MaaSize>(sizeof(instance->callbacks), result.callbacks_size));
    if (!result.callbacks || !copy_size || copy_size % sizeof(result.callbacks->connect) != 0) {
        LogError << "Invalid custom controller callback table" << VAR(path) << VAR(result.callbacks_size);
        return nullptr;
    }
    std::memcpy(&instance->callbacks, result.callbacks, copy_size);
    instance->unit = MAA_NS::CustomControlUnitLibraryHolder::create_control_unit(&instance->callbacks, instance->arg);
    if (!instance->unit) {
        LogError << "Failed to create custom control unit" << VAR(path);
        return nullptr;
    }

    // A recording controller can retain the control unit after the original controller is destroyed.
    std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> unit(instance, instance->unit.get());
    return new MAA_CTRL_NS::ControllerAgent(std::move(unit));
}
}

MaaController* MaaCustomControllerCreateFromLibrary(const char* library_path, const char* config_json)
{
    if (!library_path || !*library_path) {
        LogError << "Custom controller library path is required";
        return nullptr;
    }
    try {
        const char* config = config_json ? config_json : "{}";
        auto parsed = json::parse(config);
        if (!parsed || !parsed->is_object()) {
            LogError << "Custom controller config must be a JSON object" << VAR(library_path);
            return nullptr;
        }

        std::error_code ec;
        auto path = std::filesystem::canonical(MAA_NS::path(library_path), ec);
        if (ec) {
            LogError << "Failed to resolve custom controller library path" << VAR(library_path) << VAR(ec.message());
            return nullptr;
        }
        if (!std::filesystem::is_regular_file(path)) {
            LogError << "Expected a custom controller library file" << VAR(path);
            return nullptr;
        }
        const auto* library = load_library(path);
        return library ? create_controller(*library, config, path) : nullptr;
    }
    catch (const std::exception& ex) {
        LogError << "Failed to create custom controller from library" << VAR(library_path) << ex.what();
    }
    catch (...) {
        LogError << "Failed to create custom controller from library" << VAR(library_path);
    }
    return nullptr;
}
