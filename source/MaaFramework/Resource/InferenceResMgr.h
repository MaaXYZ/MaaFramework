#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <onnxruntime/onnxruntime_cxx_api.h>

#include "Backend/BackendPlugin.h"
#include "Common/Conf.h"
#include "InferenceContext.h"
#include "MaaUtils/NonCopyable.hpp"
#include "Vision/InferenceSession.h"

MAA_RES_NS_BEGIN

// Manages NeuralNetworkClassify / NeuralNetworkDetect sessions.
// The backend is configured by ResourceMgr when loading. The engine (onnxruntime / ncnn) is fixed once sessions are loaded,
// onnxruntime providers may still change and only affect models loaded later.
//
// Concurrency contract:
//   - mutex_ only guards short config / cache sections. It is never held across a model creation, a plugin call, an
//     ONNXRuntime call or an acquisition of the shared GPU lock (#1591), so a slow backend cannot stall unrelated
//     resource APIs such as MaaResourceSetOption, MaaResourcePost* and MaaResourceClear.
//   - A model is created from an immutable LoadConfig snapshot, not from the live members. Committing the result into
//     the cache requires the config generation to be unchanged; a reconfiguration or clear() that lands during
//     creation drops the stale session instead of mixing engines or resurrecting cleared models.
//   - Concurrent loads of the same model share one LoadSlot. Different models, and every other resource API, never
//     wait for an in-flight creation.
//   - There is deliberately no engine() accessor: a value read outside mutex_ may already be stale, and no in-tree
//     caller needs it.
class InferenceResMgr : public NonCopyable
{
public:
    InferenceResMgr();
    ~InferenceResMgr();

public:
    bool use_cpu();
    bool use_cuda(int device_id);
    bool use_directml(int device_id);
    bool use_coreml(uint32_t coreml_flag);
    bool use_webgpu(int device_id);
    // returns false if MaaFW is built without NCNN
    bool use_ncnn();
    bool use_external_backend(std::shared_ptr<BackendPlugin> backend, std::string device_id);

    bool lazy_load_classifier(const std::filesystem::path& path);
    bool lazy_load_detector(const std::filesystem::path& path);
    void clear();

public:
    MAA_VISION_NS::InferenceSessionPtr classifier(const std::string& name);
    MAA_VISION_NS::InferenceSessionPtr detector(const std::string& name);

private:
    // Immutable ONNXRuntime provider state. Published by shared_ptr, so an in-flight model creation keeps the exact
    // state it was configured with alive, while a later reconfiguration simply publishes a different OrtState.
    // Releasing the provider objects may happen on any thread that drops the last reference; it stays under the same
    // GPU lock the state was created with.
    struct OrtState
    {
        InferenceContext context;
        std::unique_ptr<Ort::SessionOptions> options;
        std::unique_ptr<Ort::MemoryInfo> memory_info;

        OrtState(InferenceContext ctx, Ort::SessionOptions session_options, Ort::MemoryInfo info);
        ~OrtState();
    };

    // Everything a model creation is allowed to read, copied under mutex_.
    struct LoadConfig
    {
        MAA_VISION_NS::InferenceEngine engine = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
        std::shared_ptr<BackendPlugin> external_backend;
        std::string external_device_id;
        std::shared_ptr<const OrtState> ort;
#ifdef MAA_WITH_NCNN
        int ncnn_threads = 0;
#endif
    };

    struct LoadSnapshot
    {
        LoadConfig config;
        std::vector<std::filesystem::path> roots;
        uint64_t generation = 0;
    };

    using CacheMap = std::unordered_map<std::string, MAA_VISION_NS::InferenceSessionPtr>;
    using RootVector = std::vector<std::filesystem::path>;

    // Guard for one model creation; all fields are read and written under mutex_.
    struct LoadSlot
    {
        std::thread::id owner { };
        bool done = false;
        std::condition_variable cv;
    };

    using InflightMap = std::unordered_map<std::string, std::shared_ptr<LoadSlot>>;

    // Removes the in-flight entry and wakes its waiters, even if the creation throws.
    class InFlightGuard : public NonCopyable
    {
    public:
        InFlightGuard(InferenceResMgr& owner, InflightMap& inflight, std::string name, std::shared_ptr<LoadSlot> slot);
        ~InFlightGuard();

        // must be called with mutex_ held
        void settle();

    private:
        InferenceResMgr& owner_;
        InflightMap& inflight_;
        std::string name_;
        std::shared_ptr<LoadSlot> slot_;
        bool settled_ = false;
    };

    MAA_VISION_NS::InferenceSessionPtr
        get_or_load(CacheMap& cache, InflightMap& inflight, const RootVector& roots, const std::string& name);
    bool begin_load(
        CacheMap& cache,
        InflightMap& inflight,
        const RootVector& roots,
        const std::string& name,
        LoadSnapshot& out_snapshot,
        std::shared_ptr<LoadSlot>& out_slot,
        MAA_VISION_NS::InferenceSessionPtr& out_session);
    std::shared_ptr<const OrtState> current_ort() const;
    void publish_ort(std::shared_ptr<const OrtState> state);
    MAA_VISION_NS::InferenceSessionPtr load(const std::string& name, const LoadSnapshot& snapshot);
    MAA_VISION_NS::InferenceSessionPtr load_ort(const std::filesystem::path& path, const LoadConfig& config);
    bool sessions_loaded_locked() const;
    bool can_switch_to(MAA_VISION_NS::InferenceEngine engine) const;
    bool reset_ort_engine();

    RootVector classifier_roots_;
    RootVector detector_roots_;

    MAA_VISION_NS::InferenceEngine engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
#ifdef MAA_WITH_NCNN
    int ncnn_threads_ = 0;
#endif
    std::shared_ptr<BackendPlugin> external_backend_;
    std::shared_ptr<const OrtState> ort_;
    std::string external_device_id_;

    Ort::Env env_ = Ort::Env(ORT_LOGGING_LEVEL_FATAL, "MaaFW");

    mutable std::mutex mutex_;
    // Bumped by every configuration or clear that makes an in-flight model creation stale.
    uint64_t config_generation_ = 0;
    CacheMap classifiers_;
    CacheMap detectors_;
    InflightMap classifier_inflight_;
    InflightMap detector_inflight_;
};

MAA_RES_NS_END
