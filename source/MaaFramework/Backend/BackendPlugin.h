#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "Common/Conf.h"
#include "MaaBackendApi/MaaBackendApi.h"
#include "MaaUtils/NonCopyable.hpp"

MAA_RES_NS_BEGIN

struct BackendManifest
{
    int schema_version = 1;
    std::string backend_id;
    uint32_t backend_abi_version = 0;
    std::string arch;
    std::string runtime_version;
    std::string library;
    std::vector<std::string> preloads;
    MaaBackendCapabilities capabilities = 0;
};

struct BackendApiTable
{
    using FnAbiVersion = uint32_t (*)();
    using FnId = const char* (*)();
    using FnCapabilities = MaaBackendCapabilities (*)();
    using FnInit = MaaBackendStatus (*)(const char*, const char*, char*, size_t);
    using FnShutdown = void (*)();
    using FnDevices = MaaBackendStatus (*)(MaaBackendDeviceList*, char*, size_t);
    using FnProbe = MaaBackendStatus (*)(const char*, const char*, char*, size_t);
    using FnDeviceInfo = MaaBackendStatus (*)(const char*, MaaBackendDeviceInfo*, char*, size_t);
    using FnDeviceUnavailable = int32_t (*)(const char*);
    using FnMarkDeviceUnavailable = void (*)(const char*, const char*);
    using FnLockAcquire = MaaBackendStatus (*)(const char*, uint32_t, char*, size_t);
    using FnLockRelease = void (*)(const char*);
    using FnSessionCreate = MaaBackendStatus (*)(
        const char*,
        const char*,
        const char*,
        const int64_t*,
        size_t,
        MaaBackendSessionHandle*,
        char*,
        size_t,
        char*,
        size_t);
    using FnSessionInfer =
        MaaBackendStatus (*)(MaaBackendSessionHandle, const MaaBackendTensorView*, MaaBackendOutputBuffer*, int32_t, char*, size_t);
    using FnOutputFree = void (*)(MaaBackendOutputBuffer*);
    using FnSessionRelease = void (*)(MaaBackendSessionHandle, int32_t);
    using FnSessionInputShape = MaaBackendStatus (*)(MaaBackendSessionHandle, int64_t*, size_t*, char*, size_t);
    using FnSessionMetadata = MaaBackendStatus (*)(MaaBackendSessionHandle, char*, size_t*, char*, size_t);

    FnAbiVersion abi_version = nullptr;
    FnId id = nullptr;
    FnCapabilities capabilities = nullptr;
    FnInit init = nullptr;
    FnShutdown shutdown = nullptr;
    FnDevices devices = nullptr;
    FnProbe probe = nullptr;
    FnDeviceInfo device_info = nullptr;
    FnDeviceUnavailable device_unavailable = nullptr;
    FnMarkDeviceUnavailable mark_device_unavailable = nullptr;
    FnLockAcquire lock_acquire = nullptr;
    FnLockRelease lock_release = nullptr;
    FnSessionCreate session_create = nullptr;
    FnSessionInfer session_infer = nullptr;
    FnOutputFree output_free = nullptr;
    FnSessionRelease session_release = nullptr;
    FnSessionInputShape session_input_shape = nullptr;
    FnSessionMetadata session_metadata = nullptr;
};

class BackendPlugin : public NonCopyable
{
public:
    ~BackendPlugin();

    static std::shared_ptr<BackendPlugin> get_or_load(std::string_view backend_id);
    static bool is_valid_backend_id(std::string_view backend_id) noexcept;
    static bool is_available(std::string_view backend_id);

    static std::optional<BackendManifest> read_manifest(const std::filesystem::path& manifest_path);

    // Whether a status describes the device rather than the model put on it. maa_backend_mark_device_unavailable is a
    // process-wide circuit breaker that lasts for the whole run, so a per-model compile or argument failure must not
    // trip it: an unrelated session would avoid hardware that is perfectly healthy.
    static bool is_device_health_failure(MaaBackendStatus status) noexcept;

    bool ready() const noexcept { return ready_; }

    const BackendManifest& manifest() const noexcept { return manifest_; }

    const BackendApiTable& api() const noexcept { return api_; }

    const std::filesystem::path& extension_dir() const noexcept { return extension_dir_; }

    std::vector<std::string> devices() const;
    bool probe(std::string_view device_id, const std::filesystem::path& model_path = { }) const;
    bool device_unavailable(std::string_view device_id) const;
    void mark_device_unavailable(std::string_view device_id, std::string_view reason) const;

private:
    BackendPlugin() = default;

    bool load_from_dir(const std::filesystem::path& extension_dir, std::string_view expected_backend_id);
    void unload();

    static std::vector<std::filesystem::path> candidate_extension_dirs(std::string_view backend_id);

    void* module_ = nullptr;
    std::vector<void*> preloaded_modules_;
    BackendApiTable api_ { };
    BackendManifest manifest_;
    std::filesystem::path extension_dir_;
    bool init_called_ = false;
    bool ready_ = false;
};

MAA_RES_NS_END
