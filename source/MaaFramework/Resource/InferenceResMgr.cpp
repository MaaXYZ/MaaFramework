#include "InferenceResMgr.h"

#include <filesystem>
#include <ranges>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#endif

#include "BackendInferenceSession.h"
#include "MLProvider.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
#include "NcnnSession.h"
#include "OrtSession.h"

MAA_RES_NS_BEGIN

namespace
{

// A reconfiguration that lands while a model is still compiling is rare, so give the configuration a few chances to
// settle before reporting the model as unloadable.
constexpr int kMaxLoadAttempts = 3;

} // namespace

InferenceResMgr::OrtState::OrtState(InferenceContext ctx, Ort::SessionOptions session_options, Ort::MemoryInfo info)
    : context(ctx)
    , options(std::make_unique<Ort::SessionOptions>(std::move(session_options)))
    , memory_info(std::make_unique<Ort::MemoryInfo>(std::move(info)))
{
}

InferenceResMgr::OrtState::~OrtState()
{
    // The last reference may be dropped by whichever thread finished a model creation. Provider objects release GPU
    // runtime state, so keep them under the shared GPU lock, like the sessions that used them (#1591).
    auto gpu_guard = context.lock();
    options.reset();
    memory_info.reset();
}

InferenceResMgr::InFlightGuard::InFlightGuard(
    InferenceResMgr& owner,
    InflightMap& inflight,
    std::string name,
    std::shared_ptr<LoadSlot> slot)
    : owner_(owner)
    , inflight_(inflight)
    , name_(std::move(name))
    , slot_(std::move(slot))
{
}

InferenceResMgr::InFlightGuard::~InFlightGuard()
{
    if (settled_) {
        return;
    }

    // Only reachable when load() throws; waiters must never keep waiting for a creation that is gone.
    std::lock_guard lock(owner_.mutex_);
    settle();
}

void InferenceResMgr::InFlightGuard::settle()
{
    settled_ = true;
    if (!slot_) {
        // a reentrant load never registered a slot
        return;
    }

    inflight_.erase(name_);
    slot_->done = true;
    slot_->cv.notify_all();
}

InferenceResMgr::InferenceResMgr()
    : ort_(
          std::make_shared<const OrtState>(
              InferenceContext { },
              Ort::SessionOptions { },
              Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault)))
{
}

InferenceResMgr::~InferenceResMgr()
{
    CacheMap classifiers;
    CacheMap detectors;
    std::shared_ptr<BackendPlugin> previous_backend;
    std::shared_ptr<const OrtState> previous_ort;
    {
        std::lock_guard lock(mutex_);
        // In-flight creations may still use this configuration; never let them repopulate a dying cache.
        ++config_generation_;
        classifier_roots_.clear();
        detector_roots_.clear();
        classifiers.swap(classifiers_);
        detectors.swap(detectors_);
        previous_backend = std::move(external_backend_);
        external_device_id_.clear();
        previous_ort = std::move(ort_);
    }

    // Everything above is destroyed here, outside mutex_: session deleters call plugin session_release and the OrtState
    // destructor takes the shared GPU lock.
}

bool InferenceResMgr::reset_ort_engine()
{
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }

    std::shared_ptr<BackendPlugin> previous_backend;
    {
        std::lock_guard lock(mutex_);
        engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
        previous_backend = std::move(external_backend_);
        external_device_id_.clear();
        ++config_generation_;
    }
    return true;
}

bool InferenceResMgr::use_cpu()
{
    if (!reset_ort_engine()) {
        return false;
    }

    LogInfo;

    // Switching away from a provider waits for the in-flight GPU work that provider protects, as before. mutex_ is not
    // involved, so the other resource APIs keep running.
    auto previous = current_ort();
    std::shared_ptr<const OrtState> state;
    {
        auto gpu_guard = previous ? previous->context.lock() : std::unique_lock<std::recursive_mutex> { };
        state = std::make_shared<const OrtState>(
            InferenceContext { },
            Ort::SessionOptions { },
            Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
    }

    publish_ort(std::move(state));
    return true;
}

bool InferenceResMgr::use_cuda(int device_id)
{
    if (!reset_ort_engine()) {
        return false;
    }

    LogInfo << VAR(device_id);

    std::shared_ptr<const OrtState> state;
    bool success = true;
    {
        auto gpu_guard = InferenceContext(true).lock();
        try {
            Ort::SessionOptions options { };
            OrtCUDAProviderOptions cuda_options { };
            cuda_options.device_id = device_id;
            options.AppendExecutionProvider_CUDA(cuda_options);
            state = std::make_shared<const OrtState>(
                InferenceContext(true),
                std::move(options),
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
        catch (const Ort::Exception& e) {
            LogError << "Failed to append CUDA execution provider" << e.what();
            success = false;
            state = std::make_shared<const OrtState>(
                InferenceContext { },
                Ort::SessionOptions { },
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
    }

    // Input tensors are created from std::vector<float> (host memory).
    // Keep CPU memory info here and let ORT move data to CUDA EP internally.
    publish_ort(std::move(state));
    if (!success) {
        return false;
    }

    LogInfo << "Using CUDA execution provider with device_id" << device_id;
    return true;
}

bool InferenceResMgr::use_directml(int device_id)
{
    if (!reset_ort_engine()) {
        return false;
    }

    LogInfo << VAR(device_id);

#ifdef MAA_WITH_DML

    std::shared_ptr<const OrtState> state;
    bool success = true;
    {
        auto gpu_guard = InferenceContext(true).lock();
        Ort::SessionOptions options { };
        Ort::Status status(OrtSessionOptionsAppendExecutionProvider_DML(options, device_id));
        if (!status.IsOK()) {
            const auto error_code = static_cast<int>(status.GetErrorCode());
            const auto error_message = status.GetErrorMessage();
            LogError << "Failed to append DML execution provider" << VAR(device_id) << VAR(error_code) << VAR(error_message);
            success = false;
            state = std::make_shared<const OrtState>(
                InferenceContext { },
                Ort::SessionOptions { },
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
        else {
            state = std::make_shared<const OrtState>(
                InferenceContext(true),
                std::move(options),
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
    }

    publish_ort(std::move(state));
    if (!success) {
        return false;
    }

    LogInfo << "Using DML execution provider with device_id" << device_id;
    return true;

#else

    LogError << "MaaFW built without DML";
    return false;

#endif
}

bool InferenceResMgr::use_webgpu(int device_id)
{
    if (!reset_ort_engine()) {
        return false;
    }

    LogInfo << VAR(device_id);

    std::shared_ptr<const OrtState> state;
    bool success = true;
    {
        auto gpu_guard = InferenceContext(true).lock();
        try {
            Ort::SessionOptions options { };
            // OrtSessionOptionsAppendExecutionProvider prefixes each key with
            // "ep.webgpuexecutionprovider.". The EP reads "deviceId"; device 0 is the default.
            std::unordered_map<std::string, std::string> webgpu_options;
            if (device_id > 0) {
                webgpu_options.emplace("deviceId", std::to_string(device_id));
            }
            options.AppendExecutionProvider("WebGPU", webgpu_options);
            state = std::make_shared<const OrtState>(
                InferenceContext(true),
                std::move(options),
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
        catch (const Ort::Exception& e) {
            // A CPU-only machine still reports the EP, then throws when no adapter exists.
            LogError << "Failed to append WebGPU execution provider" << e.what();
            success = false;
            state = std::make_shared<const OrtState>(
                InferenceContext { },
                Ort::SessionOptions { },
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
    }

    publish_ort(std::move(state));
    if (!success) {
        return false;
    }

    LogInfo << "Using WebGPU execution provider with device_id" << device_id;
    return true;
}

bool InferenceResMgr::use_coreml(uint32_t coreml_flag)
{
    if (!reset_ort_engine()) {
        return false;
    }

    LogWarn << "CoreML execution provider is deprecated and is no longer shipped. Use WebGPU instead" << VAR(coreml_flag);

#ifdef MAA_WITH_COREML

    std::shared_ptr<const OrtState> state;
    bool success = true;
    {
        auto gpu_guard = InferenceContext(true).lock();
        Ort::SessionOptions options { };
        Ort::Status status(OrtSessionOptionsAppendExecutionProvider_CoreML((OrtSessionOptions*)options, coreml_flag));
        if (!status.IsOK()) {
            const auto error_code = static_cast<int>(status.GetErrorCode());
            const auto error_message = status.GetErrorMessage();
            LogError << "Failed to append CoreML execution provider" << VAR(error_code) << VAR(error_message);
            success = false;
            state = std::make_shared<const OrtState>(
                InferenceContext { },
                Ort::SessionOptions { },
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
        else {
            state = std::make_shared<const OrtState>(
                InferenceContext((coreml_flag & COREML_FLAG_USE_CPU_ONLY) == 0),
                std::move(options),
                Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault));
        }
    }

    publish_ort(std::move(state));
    if (!success) {
        return false;
    }

    LogInfo << "Using CoreML execution provider";
    return true;

#else

    LogError << "MaaFW built without CoreML";
    return false;

#endif
}

bool InferenceResMgr::use_ncnn()
{
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::NCNN)) {
        return false;
    }

#ifdef MAA_WITH_NCNN
    const int ncnn_threads = NcnnSession::default_num_threads();
    std::shared_ptr<BackendPlugin> previous_backend;
    {
        std::lock_guard lock(mutex_);
        engine_ = MAA_VISION_NS::InferenceEngine::NCNN;
        previous_backend = std::move(external_backend_);
        external_device_id_.clear();
        ncnn_threads_ = ncnn_threads;
        ++config_generation_;
    }

    LogInfo << "Using NCNN CPU" << VAR(ncnn_threads);
    return true;
#else
    LogError << "MaaFW built without NCNN";
    return false;
#endif
}

bool InferenceResMgr::use_external_backend(std::shared_ptr<BackendPlugin> backend, std::string device_id)
{
    if (!backend || !backend->ready()) {
        LogError << "External backend is not ready";
        return false;
    }
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ExternalBackend)) {
        return false;
    }

    LogInfo << "Using external inference backend" << VAR(backend->manifest().backend_id) << VAR(device_id);

    std::shared_ptr<BackendPlugin> previous_backend;
    {
        std::lock_guard lock(mutex_);
        engine_ = MAA_VISION_NS::InferenceEngine::ExternalBackend;
        previous_backend = std::move(external_backend_);
        external_backend_ = std::move(backend);
        external_device_id_ = std::move(device_id);
        ++config_generation_;
    }
    // The previous OrtState is not released here: an in-flight model creation may still use it, and its own destructor
    // takes the shared GPU lock. Switching engines therefore does not wait for GPU work at all.
    return true;
}

bool InferenceResMgr::lazy_load_classifier(const std::filesystem::path& path)
{
    LogFunc << VAR(path);

    // roots are read by get_or_load under the same mutex
    std::unique_lock lock(mutex_);
    classifier_roots_.emplace_back(path);

    return true;
}

bool InferenceResMgr::lazy_load_detector(const std::filesystem::path& path)
{
    LogFunc << VAR(path);

    std::unique_lock lock(mutex_);
    detector_roots_.emplace_back(path);

    return true;
}

void InferenceResMgr::clear()
{
    LogFunc;

    CacheMap classifiers;
    CacheMap detectors;
    std::shared_ptr<BackendPlugin> previous_backend;
    {
        std::lock_guard lock(mutex_);

        classifier_roots_.clear();
        detector_roots_.clear();
        classifiers.swap(classifiers_);
        detectors.swap(detectors_);
        previous_backend = std::move(external_backend_);
        external_device_id_.clear();
        // Any session a worker is still creating comes from the configuration being cleared; drop it on commit.
        ++config_generation_;
    }

    // The moved-out sessions die here, outside mutex_: their deleters may call into a plugin and take the shared GPU
    // lock, which used to happen with mutex_ held.
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::classifier(const std::string& name)
{
    return get_or_load(classifiers_, classifier_inflight_, classifier_roots_, name);
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::detector(const std::string& name)
{
    return get_or_load(detectors_, detector_inflight_, detector_roots_, name);
}

bool InferenceResMgr::begin_load(
    CacheMap& cache,
    InflightMap& inflight,
    const RootVector& roots,
    const std::string& name,
    LoadSnapshot& out_snapshot,
    std::shared_ptr<LoadSlot>& out_slot,
    MAA_VISION_NS::InferenceSessionPtr& out_session)
{
    std::unique_lock lock(mutex_);

    bool reentrant = false;
    for (;;) {
        if (auto iter = cache.find(name); iter != cache.end()) {
            out_session = iter->second;
            return false;
        }

        auto iter = inflight.find(name);
        if (iter == inflight.end()) {
            break;
        }

        // Hold a reference of our own: the creator erases the map entry before waking us.
        auto slot = iter->second;
        if (slot->owner == std::this_thread::get_id()) {
            // A backend may call back into the same resource while its own session_create is running. Waiting for our
            // slot would be a self-deadlock, so this reentrant call creates a private session instead.
            reentrant = true;
            break;
        }

        // cv::wait releases mutex_, so only this model waits for the in-flight creation.
        slot->cv.wait(lock, [slot] { return slot->done; });
    }

    out_snapshot.config.engine = engine_;
    out_snapshot.config.external_backend = external_backend_;
    out_snapshot.config.external_device_id = external_device_id_;
    out_snapshot.config.ort = ort_;
#ifdef MAA_WITH_NCNN
    out_snapshot.config.ncnn_threads = ncnn_threads_;
#endif
    out_snapshot.roots = roots;
    out_snapshot.generation = config_generation_;

    if (reentrant) {
        // Never take a second slot for a name that is already loading on this thread.
        out_slot.reset();
        return true;
    }

    auto slot = std::make_shared<LoadSlot>();
    slot->owner = std::this_thread::get_id();
    inflight.emplace(name, slot);
    out_slot = std::move(slot);
    return true;
}

MAA_VISION_NS::InferenceSessionPtr
    InferenceResMgr::get_or_load(CacheMap& cache, InflightMap& inflight, const RootVector& roots, const std::string& name)
{
    // multiple taskers may share one resource, so dedup per model instead of gating the whole manager
    for (int attempt = 0; attempt < kMaxLoadAttempts; ++attempt) {
        LoadSnapshot snapshot;
        std::shared_ptr<LoadSlot> slot;
        MAA_VISION_NS::InferenceSessionPtr cached;
        if (!begin_load(cache, inflight, roots, name, snapshot, slot, cached)) {
            if (cached) {
                return cached;
            }
            // We waited for another thread's creation; its result is either cached now or needs a fresh attempt.
            continue;
        }

        // Constructed before the call: a throwing backend still wakes the waiters.
        InFlightGuard guard(*this, inflight, name, slot);

        // No lock is held across the model creation, so a slow plugin or a long ONNXRuntime compile no longer delays
        // MaaResourceSetOption, MaaResourcePost*, MaaResourceClear or the load of another model.
        auto session = load(name, snapshot);

        bool committed = false;
        {
            std::lock_guard lock(mutex_);
            committed = session && snapshot.generation == config_generation_;
            if (committed) {
                cache.emplace(name, session);
            }
            guard.settle();
        }

        if (committed) {
            return session;
        }
        if (!session) {
            // the model is missing or the backend refused it; do not retry, as before
            return nullptr;
        }

        LogWarn << "inference configuration changed while the model was loading, retry" << VAR(name);
        // session dies outside mutex_: releasing it may call into the plugin.
    }

    LogError << "failed to load a session matching the current inference configuration" << VAR(name);
    return nullptr;
}

bool InferenceResMgr::sessions_loaded_locked() const
{
    return !classifiers_.empty() || !detectors_.empty();
}

bool InferenceResMgr::can_switch_to(MAA_VISION_NS::InferenceEngine engine) const
{
    // providers of the same engine may change, only models loaded later use the new one (as before).
    // sessions of different engines are never mixed, ResourceMgr refuses such a switch before clear()
    std::unique_lock lock(mutex_);
    if (engine_ == engine || !sessions_loaded_locked()) {
        return true;
    }

    const auto current = engine_;
    lock.unlock();
    LogError << "sessions of another engine already loaded, ignore" << VAR(static_cast<int>(current)) << VAR(static_cast<int>(engine));
    return false;
}

std::shared_ptr<const InferenceResMgr::OrtState> InferenceResMgr::current_ort() const
{
    std::lock_guard lock(mutex_);
    return ort_;
}

void InferenceResMgr::publish_ort(std::shared_ptr<const OrtState> state)
{
    std::shared_ptr<const OrtState> previous;
    {
        std::lock_guard lock(mutex_);
        previous = std::exchange(ort_, std::move(state));
        ++config_generation_;
    }

    // previous is released outside mutex_, and its destructor takes the shared GPU lock.
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::load(const std::string& name, const LoadSnapshot& snapshot)
{
    const auto& roots = snapshot.roots;
    const auto& config = snapshot.config;
    LogFunc << VAR(name) << VAR(roots);

    for (const auto& root : roots | std::views::reverse) {
        auto path = root / MAA_NS::path(name);

#ifdef MAA_WITH_NCNN
        if (config.engine == MAA_VISION_NS::InferenceEngine::NCNN) {
            // NCNN is bound to the packaged models: never load onnx with onnxruntime.
            if (NcnnSession::files_exist(path)) {
                auto session = NcnnSession::create(path, config.ncnn_threads);
                if (!session) {
                    LogError << "failed to load ncnn model" << VAR(path);
                }
                return session;
            }
            if (NcnnSession::any_file_exists(path) || std::filesystem::exists(path)) {
                // this root overrides the model but does not ship a complete ncnn model
                LogError << "ncnn model is incomplete or missing, expect .ncnn.param/.ncnn.bin/.ncnn.json next to" << VAR(path);
                return nullptr;
            }
            continue;
        }
#endif

        if (!std::filesystem::exists(path)) {
            continue;
        }

        if (config.engine == MAA_VISION_NS::InferenceEngine::ExternalBackend) {
            // A backend that does not declare onnx cannot compile this model, and BackendInferenceSession refuses it,
            // so every NN model in the resource would fail to load while the accelerator is perfectly usable for the
            // OCR models it does support. Hand this model to the ONNXRuntime state in the snapshot instead: it is the
            // CPU provider unless the caller configured another one, and engine_ stays ExternalBackend.
            if (!config.external_backend || (config.external_backend->manifest().capabilities & MAA_BACKEND_CAP_ONNX) == 0) {
                LogWarn << "external backend has no onnx capability, loading the model on onnxruntime" << VAR(path);
                return load_ort(path, config);
            }

            LogDebug << "Loading external backend model" << VAR(path) << VAR(config.external_device_id);
            return BackendInferenceSession::create(config.external_backend, path, config.external_device_id);
        }

        LogDebug << VAR(path);
        return load_ort(path, config);
    }

    LogError << "model not found" << VAR(name) << VAR(roots);
    return nullptr;
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::load_ort(const std::filesystem::path& path, const LoadConfig& config)
{
    if (!config.ort || !config.ort->options || !config.ort->memory_info) {
        LogError << "onnxruntime state is not configured" << VAR(path);
        return nullptr;
    }

    return OrtSession::create(env_, path, *config.ort->options, *config.ort->memory_info, config.ort->context);
}

MAA_RES_NS_END
