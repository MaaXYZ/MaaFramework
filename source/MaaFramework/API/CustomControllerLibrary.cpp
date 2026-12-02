#include "MaaFramework/Instance/MaaController.h"

#include <exception>
#include <filesystem>
#include <map>
#include <mutex>

#define BOOST_DLL_USE_STD_FS 1
#include <boost/dll/shared_library.hpp>
#include <meojson/json.hpp>

#include "MaaPlugin/MaaCustomControllerPlugin.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

namespace
{
using Factory = decltype(&CreateCustomController);

struct ControllerLibrary
{
    boost::dll::shared_library module;
    Factory factory;
};

struct LibraryCache
{
    std::mutex mutex;
    std::map<std::filesystem::path, ControllerLibrary> libraries;
};

Factory load_factory(const std::filesystem::path& path)
{
    // Controller callbacks and release hooks can run during static destruction.
    // Keep validated libraries loaded for the lifetime of the process.
    static auto* const cache = new LibraryCache;
    {
        std::scoped_lock lock(cache->mutex);
        if (auto it = cache->libraries.find(path); it != cache->libraries.end()) {
            return it->second.factory;
        }
    }

    boost::dll::shared_library module(path, boost::dll::load_mode::rtld_now | boost::dll::load_mode::load_with_altered_search_path);
    if (!module.has("GetApiVersion") || !module.has("CreateCustomController")) {
        LogError << "Custom controller library must export GetApiVersion and CreateCustomController" << VAR(path);
        return nullptr;
    }

    uint32_t version = 0;
    try {
        version = module.get<decltype(GetApiVersion)>("GetApiVersion")();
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

    auto factory = &module.get<decltype(CreateCustomController)>("CreateCustomController");
    // A concurrent load can win the race. Release the extra loader reference
    // after unlocking because library initialization and teardown can run plugin code.
    std::scoped_lock lock(cache->mutex);
    return cache->libraries.try_emplace(path, std::move(module), factory).first->second.factory;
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
        auto factory = load_factory(path);
        if (!factory) {
            return nullptr;
        }
        auto* controller = factory(config);
        if (!controller) {
            LogError << "Custom controller factory returned null" << VAR(path);
        }
        return controller;
    }
    catch (const std::exception& ex) {
        LogError << "Failed to create custom controller from library" << VAR(library_path) << ex.what();
    }
    catch (...) {
        LogError << "Failed to create custom controller from library" << VAR(library_path);
    }
    return nullptr;
}
