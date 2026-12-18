#include "BackendPlugin.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <system_error>
#include <unordered_map>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#else
#include <dlfcn.h>
#endif

#include <meojson/json.hpp>

#include "MaaUtils/JsonExt.hpp"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
#include "MaaUtils/Runtime.h"

MAA_RES_NS_BEGIN

namespace
{

#ifdef _WIN32
void* load_shared_library(const std::filesystem::path& path)
{
    return LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
}

void free_shared_library(void* module)
{
    if (module) {
        FreeLibrary(static_cast<HMODULE>(module));
    }
}

template <typename Fn>
Fn load_symbol(void* module, const char* name)
{
    return reinterpret_cast<Fn>(GetProcAddress(static_cast<HMODULE>(module), name));
}
#else
void* load_shared_library(const std::filesystem::path& path)
{
    return dlopen(path.c_str(), RTLD_LAZY | RTLD_LOCAL);
}

void free_shared_library(void* module)
{
    if (module) {
        dlclose(module);
    }
}

template <typename Fn>
Fn load_symbol(void* module, const char* name)
{
    return reinterpret_cast<Fn>(dlsym(module, name));
}
#endif

bool is_safe_bare_filename(std::string_view value) noexcept
{
    if (value.empty() || value == "." || value == "..") {
        return false;
    }
    return value.find('/') == std::string_view::npos && value.find('\\') == std::string_view::npos
           && value.find(':') == std::string_view::npos;
}

bool is_valid_backend_id_impl(std::string_view value) noexcept
{
    if (value.empty() || value.size() > 64) {
        return false;
    }
    return std::ranges::all_of(value, [](unsigned char ch) { return std::isalnum(ch) != 0 || ch == '-' || ch == '_'; });
}

std::string current_host_arch()
{
#if defined(_M_ARM64) || defined(__aarch64__)
    return "arm64";
#elif defined(_M_X64) || defined(__x86_64__)
    return "x64";
#else
    return "unknown";
#endif
}

std::optional<MaaBackendCapabilities> parse_capability_flag(std::string_view name) noexcept
{
    constexpr std::array<std::pair<std::string_view, MaaBackendCapabilities>, 7> kTable { {
        { "onnx", MAA_BACKEND_CAP_ONNX },
        { "ocr_det", MAA_BACKEND_CAP_OCR_DET },
        { "ocr_rec", MAA_BACKEND_CAP_OCR_REC },
        { "dynamic_batch", MAA_BACKEND_CAP_DYNAMIC_BATCH },
        { "device_info", MAA_BACKEND_CAP_DEVICE_INFO },
        { "exclusive_lock", MAA_BACKEND_CAP_EXCLUSIVE_LOCK },
        { "model_introspection", MAA_BACKEND_CAP_MODEL_INTROSPECTION },
    } };
    for (const auto& [flag_name, bit] : kTable) {
        if (flag_name == name) {
            return bit;
        }
    }
    return std::nullopt;
}

} // namespace

BackendPlugin::~BackendPlugin()
{
    unload();
}

std::vector<std::filesystem::path> BackendPlugin::candidate_extension_dirs(std::string_view backend_id)
{
    std::vector<std::filesystem::path> candidates;
    const auto id_path = MAA_NS::path(backend_id);

#ifdef _WIN32
    wchar_t* env_buf = nullptr;
    size_t env_len = 0;
    if (_wdupenv_s(&env_buf, &env_len, L"MAA_BACKEND_DIR") == 0 && env_buf) {
        std::filesystem::path env_path(env_buf);
        free(env_buf);
        if (!env_path.empty()) {
            candidates.emplace_back(env_path / id_path);
            candidates.emplace_back(env_path);
        }
    }
#else
    if (const char* env_dir = std::getenv("MAA_BACKEND_DIR"); env_dir && env_dir[0] != '\0') {
        const auto env_path = MAA_NS::path(env_dir);
        candidates.emplace_back(env_path / id_path);
        candidates.emplace_back(env_path);
    }
#endif

    const auto& lib_dir = MAA_NS::library_dir();
    if (!lib_dir.empty()) {
        candidates.emplace_back(lib_dir / "extensions" / id_path);
        candidates.emplace_back(lib_dir.parent_path() / "extensions" / id_path);
    }

    // There is deliberately no current-working-directory candidate. An extension is native code that runs inside the
    // host process, and the CWD is attacker-writable for the usual launch paths (double-clicking a shortcut, a
    // download directory, a scheduled task, `\\?\UNC\...` shares), so accepting `<cwd>/extensions/<id>/manifest.json`
    // would let a dropped dll execute with the host's privileges. Only the host-configured MAA_BACKEND_DIR and the
    // packaged layout next to MaaCore are trusted roots; a host that needs another location sets MAA_BACKEND_DIR.
    return candidates;
}

bool BackendPlugin::is_valid_backend_id(std::string_view backend_id) noexcept
{
    return is_valid_backend_id_impl(backend_id);
}

bool BackendPlugin::is_device_health_failure(MaaBackendStatus status) noexcept
{
    switch (status) {
    case MAA_BACKEND_ERR_DEVICE_DISABLED:
    case MAA_BACKEND_ERR_LOCK_TIMEOUT:
    case MAA_BACKEND_ERR_INIT_FAILED:
        return true;
    default:
        return false;
    }
}

std::shared_ptr<BackendPlugin> BackendPlugin::get_or_load(std::string_view backend_id)
{
    if (!is_valid_backend_id_impl(backend_id)) {
        return nullptr;
    }

    // Hold weak_ptr so plugins unload when owning ResourceMgr/sessions release them,
    // avoiding shutdown/FreeLibrary calls inside Windows DllMain Loader Lock.
    static std::mutex s_registry_mutex;
    static std::unordered_map<std::string, std::weak_ptr<BackendPlugin>> s_plugins;

    std::lock_guard lock(s_registry_mutex);
    const std::string key(backend_id);
    if (auto it = s_plugins.find(key); it != s_plugins.end()) {
        if (auto existing = it->second.lock(); existing && existing->ready()) {
            return existing;
        }
    }

    std::error_code ec;
    for (const auto& dir : candidate_extension_dirs(backend_id)) {
        if (!std::filesystem::exists(dir / "manifest.json", ec)) {
            continue;
        }
        auto plugin = std::shared_ptr<BackendPlugin>(new BackendPlugin);
        if (plugin->load_from_dir(dir, backend_id)) {
            s_plugins[key] = plugin;
            return plugin;
        }
    }

    return nullptr;
}

bool BackendPlugin::is_available(std::string_view backend_id)
{
    return get_or_load(backend_id) != nullptr;
}

std::optional<BackendManifest> BackendPlugin::read_manifest(const std::filesystem::path& manifest_path)
{
    auto parsed_opt = json::open(manifest_path);
    if (!parsed_opt || !parsed_opt->is_object()) {
        return std::nullopt;
    }
    const auto& obj = *parsed_opt;

    BackendManifest manifest;
    if (obj.contains("schema_version") && obj.at("schema_version").is_number()) {
        manifest.schema_version = obj.at("schema_version").as_integer();
    }
    if (obj.contains("backend_id") && obj.at("backend_id").is_string()) {
        manifest.backend_id = obj.at("backend_id").as_string();
    }
    if (obj.contains("backend_abi_version") && obj.at("backend_abi_version").is_number()) {
        const auto ver = obj.at("backend_abi_version").as_integer();
        if (ver <= 0) {
            return std::nullopt;
        }
        manifest.backend_abi_version = static_cast<uint32_t>(ver);
    }
    if (obj.contains("arch") && obj.at("arch").is_string()) {
        manifest.arch = obj.at("arch").as_string();
    }
    if (obj.contains("runtime_version") && obj.at("runtime_version").is_string()) {
        manifest.runtime_version = obj.at("runtime_version").as_string();
    }
    if (obj.contains("library") && obj.at("library").is_string()) {
        manifest.library = obj.at("library").as_string();
    }
    if (obj.contains("preload") && obj.at("preload").is_array()) {
        for (const auto& entry : obj.at("preload").as_array()) {
            if (!entry.is_string()) {
                return std::nullopt;
            }
            manifest.preloads.emplace_back(entry.as_string());
        }
    }
    if (!obj.contains("capabilities") || !obj.at("capabilities").is_array()) {
        return std::nullopt;
    }
    for (const auto& entry : obj.at("capabilities").as_array()) {
        if (!entry.is_string()) {
            return std::nullopt;
        }
        const auto flag = parse_capability_flag(entry.as_string());
        if (!flag) {
            return std::nullopt;
        }
        manifest.capabilities |= *flag;
    }

    if (manifest.schema_version != 1 || manifest.backend_id.empty() || manifest.library.empty() || manifest.backend_abi_version == 0) {
        return std::nullopt;
    }
    return manifest;
}

bool BackendPlugin::load_from_dir(const std::filesystem::path& raw_extension_dir, std::string_view expected_backend_id)
{
    std::error_code abs_ec;
    const auto extension_dir = std::filesystem::weakly_canonical(raw_extension_dir, abs_ec);
    const auto& resolved_dir = (!abs_ec && !extension_dir.empty()) ? extension_dir : raw_extension_dir;

    LogFunc << VAR(resolved_dir) << VAR(expected_backend_id);

    const auto manifest = read_manifest(resolved_dir / "manifest.json");
    if (!manifest) {
        LogWarn << "Invalid backend manifest" << VAR(resolved_dir);
        return false;
    }
    if (manifest->backend_id != expected_backend_id || !is_valid_backend_id(manifest->backend_id)) {
        LogWarn << "Backend manifest id mismatch" << VAR(manifest->backend_id) << VAR(expected_backend_id);
        return false;
    }
    if (manifest->backend_abi_version != MAA_BACKEND_ABI_VERSION) {
        LogWarn << "Backend ABI version mismatch" << VAR(manifest->backend_abi_version);
        return false;
    }
    const std::string host_arch = current_host_arch();
    if (!manifest->arch.empty() && host_arch != "unknown" && manifest->arch != host_arch) {
        LogWarn << "Backend arch mismatch" << VAR(manifest->arch) << VAR(host_arch);
        return false;
    }
    if (!is_safe_bare_filename(manifest->library)) {
        LogWarn << "Unsafe backend library name" << VAR(manifest->library);
        return false;
    }
    for (const auto& preload : manifest->preloads) {
        if (!is_safe_bare_filename(preload)) {
            LogWarn << "Unsafe backend preload name" << VAR(preload);
            return false;
        }
    }

    std::error_code ec;
    const auto main_lib = resolved_dir / MAA_NS::path(manifest->library);
    if (!std::filesystem::exists(main_lib, ec)) {
        LogWarn << "Backend library does not exist" << VAR(main_lib);
        return false;
    }

    for (const auto& preload : manifest->preloads) {
        const auto preload_path = resolved_dir / MAA_NS::path(preload);
        if (!std::filesystem::exists(preload_path, ec)) {
            continue;
        }
        if (void* mod = load_shared_library(preload_path)) {
            preloaded_modules_.emplace_back(mod);
        }
    }

    module_ = load_shared_library(main_lib);
    if (!module_) {
        LogError << "Failed to load backend library" << VAR(main_lib);
        unload();
        return false;
    }

    api_.abi_version = load_symbol<BackendApiTable::FnAbiVersion>(module_, "maa_backend_abi_version");
    api_.id = load_symbol<BackendApiTable::FnId>(module_, "maa_backend_id");
    api_.capabilities = load_symbol<BackendApiTable::FnCapabilities>(module_, "maa_backend_capabilities");
    api_.init = load_symbol<BackendApiTable::FnInit>(module_, "maa_backend_init");
    api_.shutdown = load_symbol<BackendApiTable::FnShutdown>(module_, "maa_backend_shutdown");
    api_.devices = load_symbol<BackendApiTable::FnDevices>(module_, "maa_backend_devices");
    api_.probe = load_symbol<BackendApiTable::FnProbe>(module_, "maa_backend_probe");
    api_.device_info = load_symbol<BackendApiTable::FnDeviceInfo>(module_, "maa_backend_device_info");
    api_.device_unavailable = load_symbol<BackendApiTable::FnDeviceUnavailable>(module_, "maa_backend_device_unavailable");
    api_.mark_device_unavailable = load_symbol<BackendApiTable::FnMarkDeviceUnavailable>(module_, "maa_backend_mark_device_unavailable");
    api_.lock_acquire = load_symbol<BackendApiTable::FnLockAcquire>(module_, "maa_backend_lock_acquire");
    api_.lock_release = load_symbol<BackendApiTable::FnLockRelease>(module_, "maa_backend_lock_release");
    api_.session_create = load_symbol<BackendApiTable::FnSessionCreate>(module_, "maa_backend_session_create");
    api_.session_infer = load_symbol<BackendApiTable::FnSessionInfer>(module_, "maa_backend_session_infer");
    api_.output_free = load_symbol<BackendApiTable::FnOutputFree>(module_, "maa_backend_output_free");
    api_.session_release = load_symbol<BackendApiTable::FnSessionRelease>(module_, "maa_backend_session_release");
    api_.session_input_shape = load_symbol<BackendApiTable::FnSessionInputShape>(module_, "maa_backend_session_input_shape");
    api_.session_metadata = load_symbol<BackendApiTable::FnSessionMetadata>(module_, "maa_backend_session_metadata");

    if (!api_.abi_version || !api_.id || !api_.capabilities || !api_.init || !api_.shutdown || !api_.devices || !api_.probe
        || !api_.device_info || !api_.device_unavailable || !api_.mark_device_unavailable || !api_.lock_acquire || !api_.lock_release
        || !api_.session_create || !api_.session_infer || !api_.output_free || !api_.session_release) {
        LogError << "Backend library is missing required C ABI symbols" << VAR(main_lib);
        unload();
        return false;
    }

    if (api_.abi_version() != MAA_BACKEND_ABI_VERSION) {
        LogError << "Backend runtime ABI version mismatch" << VAR(api_.abi_version());
        unload();
        return false;
    }

    const char* runtime_id = api_.id();
    if (!runtime_id || std::string_view(runtime_id) != expected_backend_id) {
        LogError << "Backend runtime id mismatch" << VAR(expected_backend_id);
        unload();
        return false;
    }

    const MaaBackendCapabilities runtime_caps = api_.capabilities();
    if (runtime_caps != manifest->capabilities) {
        LogError << "Backend runtime capabilities mismatch" << VAR(runtime_caps) << VAR(manifest->capabilities);
        unload();
        return false;
    }

    if ((runtime_caps & MAA_BACKEND_CAP_MODEL_INTROSPECTION) != 0 && (!api_.session_input_shape || !api_.session_metadata)) {
        LogError << "Backend declares model_introspection without required exports";
        unload();
        return false;
    }

    const auto plugins_xml = resolved_dir / "plugins.xml";
    const std::string xml_utf8 = std::filesystem::exists(plugins_xml, ec) ? MAA_NS::path_to_utf8_string(plugins_xml) : std::string();
    std::array<char, 512> err_buf { };
    if (api_.init(nullptr, xml_utf8.c_str(), err_buf.data(), err_buf.size()) != MAA_BACKEND_OK) {
        LogError << "Backend runtime init failed" << VAR(err_buf.data());
        unload();
        return false;
    }

    init_called_ = true;
    manifest_ = *manifest;
    extension_dir_ = resolved_dir;
    ready_ = true;
    LogInfo << "Loaded generic inference backend" << VAR(manifest_.backend_id) << VAR(manifest_.runtime_version) << VAR(extension_dir_);
    return true;
}

void BackendPlugin::unload()
{
    if (init_called_ && api_.shutdown) {
        api_.shutdown();
        init_called_ = false;
    }
    api_ = { };
    if (module_) {
        free_shared_library(module_);
        module_ = nullptr;
    }
    for (auto it = preloaded_modules_.rbegin(); it != preloaded_modules_.rend(); ++it) {
        free_shared_library(*it);
    }
    preloaded_modules_.clear();
    ready_ = false;
}

std::vector<std::string> BackendPlugin::devices() const
{
    if (!ready_ || !api_.devices) {
        return { };
    }
    MaaBackendDeviceList list { };
    std::array<char, 512> err_buf { };
    if (api_.devices(&list, err_buf.data(), err_buf.size()) != MAA_BACKEND_OK) {
        LogWarn << "Failed to query backend devices" << VAR(manifest_.backend_id) << VAR(err_buf.data());
        return { };
    }
    std::vector<std::string> out;
    const size_t count = std::min(list.count, static_cast<size_t>(MAA_BACKEND_MAX_DEVICES));
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const size_t len = strnlen(list.device_ids[i], MAA_BACKEND_DEVICE_ID_CAP);
        if (len > 0) {
            out.emplace_back(list.device_ids[i], len);
        }
    }
    return out;
}

bool BackendPlugin::probe(std::string_view device_id, const std::filesystem::path& model_path) const
{
    if (!ready_ || !api_.probe || device_id.empty()) {
        return false;
    }
    const std::string dev_str(device_id);
    const std::string model_utf8 = model_path.empty() ? std::string() : MAA_NS::path_to_utf8_string(model_path);
    std::array<char, 512> err_buf { };
    const MaaBackendStatus st =
        api_.probe(dev_str.c_str(), model_utf8.empty() ? nullptr : model_utf8.c_str(), err_buf.data(), err_buf.size());
    if (st != MAA_BACKEND_OK) {
        LogDebug << "Backend probe failed" << VAR(manifest_.backend_id) << VAR(dev_str) << VAR(err_buf.data());
        return false;
    }
    return true;
}

bool BackendPlugin::device_unavailable(std::string_view device_id) const
{
    if (!ready_ || !api_.device_unavailable || device_id.empty()) {
        return true;
    }
    const std::string dev_str(device_id);
    return api_.device_unavailable(dev_str.c_str()) != 0;
}

void BackendPlugin::mark_device_unavailable(std::string_view device_id, std::string_view reason) const
{
    if (!ready_ || !api_.mark_device_unavailable || device_id.empty()) {
        return;
    }
    const std::string dev_str(device_id);
    const std::string reason_str(reason);
    api_.mark_device_unavailable(dev_str.c_str(), reason_str.c_str());
}

MAA_RES_NS_END
