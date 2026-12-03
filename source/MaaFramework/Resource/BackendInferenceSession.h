#pragma once

#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "Backend/BackendPlugin.h"
#include "Common/Conf.h"
#include "Vision/InferenceSession.h"

MAA_RES_NS_BEGIN

// InferenceSession on top of the generic MaaBackendApi C ABI.
//
// Locking contract (why session_infer gets caller_holds_lock = 0 and why the host's shared GPU lock is not taken):
//   - MaaBackendApi has two independent serialization layers. The host's InferenceContext lock (#1591) protects
//     ONNXRuntime/DirectML driver state that several sessions of *that* runtime share inside one process. An external
//     backend owns its own runtime state, and BackendPlugin::get_or_load hands the same plugin instance to every
//     resource, so two resources on one backend already share the backend's internal device lock.
//   - caller_holds_lock is the host telling the backend "I already hold maa_backend_lock_acquire(device) on this
//     thread". The host never acquires it, so the flag must stay 0: passing 1 while the lock is free lets a backend
//     skip its own guard, and acquiring it and then calling with 0 deadlocks backends whose device lock is not
//     recursive. Adopting maa_backend_lock_acquire is a backend-visible protocol change and is tracked separately.
//   - mutex_ below only guards this session's handle and output buffer.
class BackendInferenceSession : public MAA_VISION_NS::InferenceSession
{
public:
    static std::shared_ptr<BackendInferenceSession> create(
        std::shared_ptr<BackendPlugin> backend,
        const std::filesystem::path& path,
        std::string device_id,
        std::string cache_subdir = "onnx");

    virtual ~BackendInferenceSession() override;

public:
    virtual MAA_VISION_NS::InferenceEngine engine() const override { return MAA_VISION_NS::InferenceEngine::ExternalBackend; }

    virtual const std::vector<int64_t>& input_shape() const override { return input_shape_; }

    virtual std::optional<MAA_VISION_NS::InferenceOutput> run(const std::vector<float>& input) const override;

    virtual const std::unordered_map<std::string, std::string>& metadata() const override { return metadata_; }

    std::string exec_device() const;

private:
    BackendInferenceSession(
        std::shared_ptr<BackendPlugin> backend,
        std::filesystem::path model_path,
        std::string device_id,
        std::string cache_subdir);

    bool create_handle_on_device(
        const std::string& target_device,
        const int64_t* input_shape,
        size_t rank,
        std::string& out_exec_device,
        std::string& out_err,
        MaaBackendStatus& out_status) const;
    bool init_session();
    // Moves this session onto the backend's "CPU" device after an inference failure. failure_status decides whether
    // the device is also put on the process-wide breaker: only a device-level failure may do that.
    bool try_fallback_cpu(MaaBackendStatus failure_status) const;

    std::shared_ptr<BackendPlugin> backend_;
    std::filesystem::path model_path_;
    std::string cache_subdir_;

    mutable std::mutex mutex_;
    mutable std::string device_id_;
    mutable std::string exec_device_;
    mutable MaaBackendSessionHandle handle_ = 0;
    mutable MaaBackendOutputBuffer output_buf_ { };
    mutable bool using_fallback_cpu_ = false;

    std::vector<int64_t> input_shape_;
    std::unordered_map<std::string, std::string> metadata_;
};

MAA_RES_NS_END
