#include "InferenceResMgr.h"

#include <filesystem>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#endif

#include "MLProvider.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
#include "NcnnSession.h"
#include "OrtSession.h"

MAA_RES_NS_BEGIN

InferenceResMgr::InferenceResMgr()
    : memory_info_(Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault))
{
}

InferenceResMgr::~InferenceResMgr()
{
    auto lock = context_.lock();
    classifiers_.clear();
    detectors_.clear();
    options_ = Ort::SessionOptions(nullptr);
}

bool InferenceResMgr::use_cpu()
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }
    engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
    openvino_ = false;

    LogInfo;

    auto lock = context_.lock();
    context_ = { };
    options_ = { };
    memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
    return true;
}

bool InferenceResMgr::use_cuda(int device_id)
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }
    engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
    openvino_ = false;

    LogInfo << VAR(device_id);

    auto lock = InferenceContext(true).lock();
    context_ = { };
    try {
        options_ = { };
        OrtCUDAProviderOptions cuda_options { };
        cuda_options.device_id = device_id;
        options_.AppendExecutionProvider_CUDA(cuda_options);
        context_ = InferenceContext(true);
    }
    catch (const Ort::Exception& e) {
        LogError << "Failed to append CUDA execution provider" << e.what();
        options_ = { };
        memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
        return false;
    }

    // Input tensors are created from std::vector<float> (host memory).
    // Keep CPU memory info here and let ORT move data to CUDA EP internally.
    memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

    LogInfo << "Using CUDA execution provider with device_id" << device_id;
    return true;
}

bool InferenceResMgr::use_directml(int device_id)
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }
    engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
    openvino_ = false;

    LogInfo << VAR(device_id);

#ifdef MAA_WITH_DML

    auto lock = InferenceContext(true).lock();
    context_ = { };
    options_ = { };
    Ort::Status status(OrtSessionOptionsAppendExecutionProvider_DML(options_, device_id));
    if (!status.IsOK()) {
        const auto error_code = static_cast<int>(status.GetErrorCode());
        const auto error_message = status.GetErrorMessage();
        LogError << "Failed to append DML execution provider" << VAR(device_id) << VAR(error_code) << VAR(error_message);
        options_ = { };
        memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
        return false;
    }

    memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

    LogInfo << "Using DML execution provider with device_id" << device_id;
    context_ = InferenceContext(true);
    return true;

#else

    LogError << "MaaFW built without DML";
    return false;

#endif
}

bool InferenceResMgr::use_openvino(bool npu)
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }

    auto lock = InferenceContext(true).lock();
    try {
        Ort::SessionOptions options;
        options.AppendExecutionProvider_OpenVINO_V2(
            { { "device_type", npu ? "NPU" : "CPU" }, { "disable_dynamic_shapes", npu ? "true" : "false" } });
        options_ = std::move(options);
    }
    catch (const Ort::Exception& e) {
        LogWarn << "Cannot enable OpenVINO" << e.what();
        return false;
    }

    engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
    openvino_ = true;
    context_ = InferenceContext(npu);
    memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
    LogInfo << "Using OpenVINO" << (npu ? "NPU" : "CPU");
    return true;
}

bool InferenceResMgr::use_webgpu(int device_id)
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }
    engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
    openvino_ = false;

    LogInfo << VAR(device_id);

    auto lock = InferenceContext(true).lock();
    context_ = { };
    try {
        options_ = { };
        // OrtSessionOptionsAppendExecutionProvider prefixes each key with
        // "ep.webgpuexecutionprovider.". The EP reads "deviceId"; device 0 is the default.
        std::unordered_map<std::string, std::string> webgpu_options;
        if (device_id > 0) {
            webgpu_options.emplace("deviceId", std::to_string(device_id));
        }
        options_.AppendExecutionProvider("WebGPU", webgpu_options);
        context_ = InferenceContext(true);
    }
    catch (const Ort::Exception& e) {
        // A CPU-only machine still reports the EP, then throws when no adapter exists.
        LogError << "Failed to append WebGPU execution provider" << e.what();
        options_ = { };
        memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
        return false;
    }

    memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

    LogInfo << "Using WebGPU execution provider with device_id" << device_id;
    return true;
}

bool InferenceResMgr::use_coreml(uint32_t coreml_flag)
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::ONNXRuntime)) {
        return false;
    }
    engine_ = MAA_VISION_NS::InferenceEngine::ONNXRuntime;
    openvino_ = false;

    LogWarn << "CoreML execution provider is deprecated and is no longer shipped. Use WebGPU instead" << VAR(coreml_flag);

#ifdef MAA_WITH_COREML

    auto lock = InferenceContext(true).lock();
    context_ = { };
    options_ = { };
    Ort::Status status(OrtSessionOptionsAppendExecutionProvider_CoreML((OrtSessionOptions*)options_, coreml_flag));
    if (!status.IsOK()) {
        const auto error_code = static_cast<int>(status.GetErrorCode());
        const auto error_message = status.GetErrorMessage();
        LogError << "Failed to append CoreML execution provider" << VAR(error_code) << VAR(error_message);
        options_ = { };
        memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
        return false;
    }

    memory_info_ = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);

    LogInfo << "Using CoreML execution provider";
    context_ = InferenceContext((coreml_flag & COREML_FLAG_USE_CPU_ONLY) == 0);
    return true;

#else

    LogError << "MaaFW built without CoreML";
    return false;

#endif
}

bool InferenceResMgr::use_ncnn()
{
    std::unique_lock config_lock(mutex_);
    if (!can_switch_to(MAA_VISION_NS::InferenceEngine::NCNN)) {
        return false;
    }

#ifdef MAA_WITH_NCNN
    engine_ = MAA_VISION_NS::InferenceEngine::NCNN;
    ncnn_threads_ = NcnnSession::default_num_threads();

    LogInfo << "Using NCNN CPU" << VAR(ncnn_threads_);
    return true;
#else
    LogError << "MaaFW built without NCNN";
    return false;
#endif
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

    std::unique_lock lock(mutex_);

    classifier_roots_.clear();
    detector_roots_.clear();
    classifiers_.clear();
    detectors_.clear();
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::classifier(const std::string& name)
{
    return get_or_load(classifiers_, name, classifier_roots_);
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::detector(const std::string& name)
{
    return get_or_load(detectors_, name, detector_roots_);
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::get_or_load(
    std::unordered_map<std::string, MAA_VISION_NS::InferenceSessionPtr>& cache,
    const std::string& name,
    const std::vector<std::filesystem::path>& roots)
{
    // multiple taskers may share one resource, guard lookup + load + insert
    std::unique_lock lock(mutex_);

    if (auto iter = cache.find(name); iter != cache.end()) {
        return iter->second;
    }

    auto session = load(name, roots);
    if (session) {
        cache.emplace(name, session);
    }

    return session;
}

bool InferenceResMgr::can_switch_to(MAA_VISION_NS::InferenceEngine engine) const
{
    // providers of the same engine may change, only models loaded later use the new one (as before).
    // sessions of different engines are never mixed, ResourceMgr refuses such a switch before clear()
    if (engine_ == engine || (classifiers_.empty() && detectors_.empty())) {
        return true;
    }

    LogError << "sessions of another engine already loaded, ignore" << VAR(static_cast<int>(engine_)) << VAR(static_cast<int>(engine));
    return false;
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::load(const std::string& name, const std::vector<std::filesystem::path>& roots)
{
    LogFunc << VAR(name) << VAR(roots);

    for (const auto& root : roots | std::views::reverse) {
        auto path = root / MAA_NS::path(name);

#ifdef MAA_WITH_NCNN
        if (engine_ == MAA_VISION_NS::InferenceEngine::NCNN) {
            // NCNN is bound to the packaged models: never load onnx with onnxruntime.
            if (NcnnSession::files_exist(path)) {
                auto session = NcnnSession::create(path, ncnn_threads_);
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

        LogDebug << VAR(path);
        return load_ort(path);
    }

    LogError << "model not found" << VAR(name) << VAR(roots);
    return nullptr;
}

MAA_VISION_NS::InferenceSessionPtr InferenceResMgr::load_ort(const std::filesystem::path& path)
{
    auto session = OrtSession::create(env_, path, options_, memory_info_, context_);
    if (session && openvino_) {
        LogInfo << "OpenVINO model initialized" << VAR(path);
    }
    if (!session && openvino_) {
        LogWarn << "OpenVINO model initialization failed, retrying on CPU" << VAR(path);
        return OrtSession::create(env_, path, Ort::SessionOptions(), memory_info_);
    }
    return session;
}

MAA_RES_NS_END
