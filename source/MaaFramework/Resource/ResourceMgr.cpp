#include "ResourceMgr.h"

#include <algorithm>
#include <tuple>

#include "Backend/BackendPlugin.h"
#include "Global/PluginMgr.h"
#include "MLProvider.h"
#include "MaaFramework/MaaMsg.h"
#include "MaaUtils/GpuOption.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"
#include "PipelineDumper.h"
#include "PipelineParser.h"

namespace
{
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
constexpr MaaInferenceExecutionProvider kCoreMLProvider = MaaInferenceExecutionProvider_CoreML;
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
} // namespace

MAA_RES_NS_BEGIN

ResourceMgr::ResourceMgr()
{
    LogFunc;

    auto& plugin_mgr = MAA_GLOBAL_NS::PluginMgr::get_instance();
    plugin_mgr.instance_created();
    LogInfo << VAR(plugin_mgr.get_names());

    for (const auto& sink : plugin_mgr.get_res_sinks()) {
        notifier_.add_plugin_sink(sink, this);
    }

    res_loader_ =
        std::make_unique<AsyncRunner<PostPathItem>>(std::bind(&ResourceMgr::run_load, this, std::placeholders::_1, std::placeholders::_2));
    notifier_.notify_plugins(this, MaaMsg_Resource_Created, json::object { });
}

ResourceMgr::~ResourceMgr()
{
    LogFunc;

    res_loader_->release();
    notifier_.notify_plugins(this, MaaMsg_Resource_Destroying, json::object { });
    MAA_GLOBAL_NS::PluginMgr::get_instance().instance_destroyed();
}

bool ResourceMgr::set_option(MaaResOption key, MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogFunc << VAR(key) << VAR_VOIDP(value) << VAR(val_size);

    switch (key) {
    case MaaResOption_InferenceDevice:
        return set_inference_device(value, val_size);

    case MaaResOption_InferenceExecutionProvider:
        return set_inference_execution_provider(value, val_size);

    case MaaResOption_WeChatOCR:
        return set_wechat_ocr(value, val_size);

    case MaaResOption_InferenceBackend:
        return set_inference_backend(value, val_size);

    default:
        LogError << "Unknown key" << VAR(key) << VAR(value);
        return false;
    }
}

bool ResourceMgr::set_wechat_ocr(MaaOptionValue value, MaaOptionValueSize val_size)
{
    if (!value || val_size == 0 || val_size > 1024 * 1024) {
        return false;
    }
    std::string config_text(static_cast<const char*>(value), static_cast<size_t>(val_size));
    if (config_text.back() == '\0') {
        config_text.pop_back();
    }
    auto config = json::parse(config_text);
    if (!config || !config->is_object()) {
        return false;
    }
    std::unique_lock lock(inference_mutex_);
    if (inference_locked_) {
        LogError << "Configure WeChatOCR before loading resources; clear resources before reconfiguring";
        return false;
    }
    return ocr_res_.configure_wechat(*config);
}

MaaResId ResourceMgr::post_bundle(const std::filesystem::path& path)
{
    return post_path(PostPathType::Bundle, path);
}

MaaResId ResourceMgr::post_ocr_model(const std::filesystem::path& path)
{
    return post_path(PostPathType::OcrModel, path);
}

MaaResId ResourceMgr::post_pipeline(const std::filesystem::path& path)
{
    return post_path(PostPathType::Pipeline, path);
}

MaaResId ResourceMgr::post_image(const std::filesystem::path& path)
{
    return post_path(PostPathType::Image, path);
}

MaaResId ResourceMgr::post_path(PostPathType type, const std::filesystem::path& path)
{
    LogInfo << VAR(static_cast<int>(type)) << VAR(path);

    if (!check_stop()) {
        return MaaInvalidId;
    }

    // lock the inference engine (NCNN or not) before enqueue, so the loader thread never switches it.
    // hold the mutex until enqueued, so clear() cannot unlock it in between
    std::unique_lock lock(inference_mutex_);
    inference_locked_ = true;

    valid_ = false;
    {
        std::scoped_lock hash_lock(hash_mutex_);
        hash_cache_.clear();
    }

    if (!res_loader_) {
        LogError << "res_loader_ is nullptr";
        return MaaInvalidId;
    }

    return res_loader_->post(PostPathItem { .type = type, .path = path });
}

MaaStatus ResourceMgr::status(MaaResId res_id) const
{
    if (!res_loader_) {
        LogError << "res_loader_ is nullptr";
        return MaaStatus_Invalid;
    }
    return static_cast<MaaStatus>(res_loader_->status(res_id));
}

MaaStatus ResourceMgr::wait(MaaResId res_id) const
{
    if (!res_loader_) {
        LogError << "res_loader_ is nullptr";
        return false;
    }
    res_loader_->wait(res_id);
    return status(res_id);
}

bool ResourceMgr::valid() const
{
    return valid_;
}

// https://stackoverflow.com/questions/20511347/a-good-hash-function-for-a-vector
size_t vec_hash(const std::vector<size_t>& vec)
{
    size_t seed = vec.size();
    for (auto x : vec) {
        x = ((x >> 16) ^ x) * 0x45d9f3b;
        x = ((x >> 16) ^ x) * 0x45d9f3b;
        x = (x >> 16) ^ x;
        seed ^= x + 0x9e3779b9 + (seed << 6) + (seed >> 2);
    }
    return seed;
}

std::optional<json::object> ResourceMgr::get_load_detail(MaaResId res_id) const
{
    std::scoped_lock lock(load_details_mutex_);
    auto it = load_details_.find(res_id);
    if (it == load_details_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::string ResourceMgr::get_hash() const
{
    std::scoped_lock lock(hash_mutex_);
    return hash_cache_;
}

std::vector<std::string> ResourceMgr::get_node_list() const
{
    return pipeline_res_.get_node_list();
}

std::vector<std::string> ResourceMgr::get_custom_recognition_list() const
{
    std::vector<std::string> result;
    result.reserve(custom_recognition_sessions_.size());
    for (const auto& [name, _] : custom_recognition_sessions_) {
        result.emplace_back(name);
    }
    return result;
}

std::vector<std::string> ResourceMgr::get_custom_action_list() const
{
    std::vector<std::string> result;
    result.reserve(custom_action_sessions_.size());
    for (const auto& [name, _] : custom_action_sessions_) {
        result.emplace_back(name);
    }
    return result;
}

MaaSinkId ResourceMgr::add_sink(MaaEventCallback callback, void* trans_arg)
{
    return notifier_.add_sink(callback, trans_arg);
}

void ResourceMgr::remove_sink(MaaSinkId sink_id)
{
    notifier_.remove_sink(sink_id);
}

void ResourceMgr::clear_sinks()
{
    notifier_.clear_sinks();
}

void ResourceMgr::post_stop()
{
    LogFunc;

    need_to_stop_ = true;

    if (res_loader_ && res_loader_->running()) {
        res_loader_->clear();
    }
}

std::string ResourceMgr::calc_hash()
{
    std::vector<size_t> filesizes;
    for (const auto& p : paths_) {
        if (!std::filesystem::exists(p)) {
            LogError << "path not exists" << VAR(p);
            continue;
        }

        if (std::filesystem::is_regular_file(p)) {
            filesizes.emplace_back(std::filesystem::file_size(p));
            continue;
        }

        if (!std::filesystem::is_directory(p)) {
            LogError << "path is not a file or directory" << VAR(p);
            continue;
        }

        for (const auto& entry : std::filesystem::recursive_directory_iterator(p)) {
            if (!entry.is_regular_file()) {
                continue;
            }
            filesizes.emplace_back(entry.file_size());
        }
    }
    size_t hash = vec_hash(filesizes);

    std::stringstream ss;
    ss << std::hex << hash;
    std::string result = std::move(ss).str();
    {
        std::scoped_lock lock(hash_mutex_);
        hash_cache_ = result;
    }

    LogInfo << VAR(result);
    return result;
}

bool ResourceMgr::running() const
{
    return res_loader_ && res_loader_->running();
}

bool ResourceMgr::clear()
{
    LogFunc;

    // check running and unlock the inference backend atomically against post_path
    std::unique_lock lock(inference_mutex_);

    if (running()) {
        LogError << "running, ignore clear";
        return false;
    }

    {
        std::scoped_lock details_lock(load_details_mutex_);
        load_details_.clear();
    }
    default_pipeline_.clear();
    pipeline_res_.clear();
    ocr_res_.clear();
    inference_res_.clear();
    template_res_.clear();
    paths_.clear();
    {
        std::scoped_lock hash_lock(hash_mutex_);
        hash_cache_.clear();
    }

    inference_locked_ = false;
    inference_device_setted_ = false;
    active_non_ort_engine_ = false;

    valid_ = true;

    return true;
}

bool ResourceMgr::override_pipeline(const json::value& pipeline_override)
{
    LogInfo << VAR(pipeline_override);

    std::set<std::string> existing_keys;
    return pipeline_res_.parse_and_override(pipeline_override, existing_keys, default_pipeline_);
}

bool ResourceMgr::override_next(const std::string& node_name, const std::vector<std::string>& next)
{
    LogInfo << VAR(node_name) << VAR(next);

    pipeline_res_.clear_field_source(node_name, "next");
    if (!PipelineParser::parse_next(next, pipeline_res_.get_pipeline_data_map()[node_name].next)) {
        LogError << "failed to parse_next" << VAR(next);
        return false;
    }

    return true;
}

bool ResourceMgr::override_image(const std::string& image_name, const cv::Mat& image)
{
    LogInfo << VAR(image_name) << VAR(image);

    template_res_.set_image(image_name, image);
    return true;
}

std::optional<json::object> ResourceMgr::get_node_data(const std::string& node_name) const
{
    const auto& pp_map = pipeline_res_.get_pipeline_data_map();
    auto it = pp_map.find(node_name);
    if (it == pp_map.end()) {
        return std::nullopt;
    }

    return PipelineDumper::dump(it->second);
}

bool ResourceMgr::register_custom_recognition(const std::string& name, MaaCustomRecognitionCallback recognition, void* trans_arg)
{
    LogDebug << VAR(name) << VAR_VOIDP(recognition) << VAR_VOIDP(trans_arg);

    if (name.empty() || !recognition) {
        LogError << "empty name or handle";
        return false;
    }

    if (custom_recognition_sessions_.contains(name) || custom_action_sessions_.contains(name)) {
        LogError << "custom name already registered" << VAR(name);
        return false;
    }

    return custom_recognition_sessions_.emplace(name, CustomRecognitionSession { .recognition = recognition, .trans_arg = trans_arg })
        .second;
}

void ResourceMgr::unregister_custom_recognition(const std::string& name)
{
    LogDebug << VAR(name);

    if (name.empty()) {
        LogError << "empty name or handle";
        return;
    }
    custom_recognition_sessions_.erase(name);
}

void ResourceMgr::clear_custom_recognition()
{
    LogTrace;

    custom_recognition_sessions_.clear();
}

bool ResourceMgr::register_custom_action(const std::string& name, MaaCustomActionCallback action, void* trans_arg)
{
    LogDebug << VAR(name) << VAR_VOIDP(action) << VAR_VOIDP(trans_arg);

    if (name.empty() || !action) {
        LogError << "empty name or handle";
        return false;
    }

    if (custom_recognition_sessions_.contains(name) || custom_action_sessions_.contains(name)) {
        LogError << "custom name already registered" << VAR(name);
        return false;
    }

    return custom_action_sessions_.emplace(name, CustomActionSession { .action = action, .trans_arg = trans_arg }).second;
}

void ResourceMgr::unregister_custom_action(const std::string& name)
{
    LogDebug << VAR(name);

    if (name.empty()) {
        LogError << "empty name or handle";
        return;
    }
    custom_action_sessions_.erase(name);
}

void ResourceMgr::clear_custom_action()
{
    LogTrace;

    custom_action_sessions_.clear();
}

CustomRecognitionSession ResourceMgr::custom_recognition(const std::string& name) const
{
    auto it = custom_recognition_sessions_.find(name);
    if (it == custom_recognition_sessions_.end()) {
        return { };
    }

    return it->second;
}

CustomActionSession ResourceMgr::custom_action(const std::string& name) const
{
    auto it = custom_action_sessions_.find(name);
    if (it == custom_action_sessions_.end()) {
        return { };
    }

    return it->second;
}

const std::unordered_set<MaaInferenceExecutionProvider>& ResourceMgr::available_providers()
{
    static std::unordered_set<MaaInferenceExecutionProvider> s_provider_cache;
    if (!s_provider_cache.empty()) {
        return s_provider_cache;
    }

    auto all_providers_vec = Ort::GetAvailableProviders();
    LogInfo << VAR(all_providers_vec);

    for (const auto& name : all_providers_vec) {
        if (name == "CPUExecutionProvider") {
            s_provider_cache.emplace(MaaInferenceExecutionProvider_CPU);
        }
        else if (name == "DmlExecutionProvider") {
#ifdef MAA_WITH_DML
            s_provider_cache.emplace(MaaInferenceExecutionProvider_DirectML);
#else
            LogDebug << "MaaFW built without DirectML";
#endif
        }
        else if (name == "CoreMLExecutionProvider") {
#ifdef MAA_WITH_COREML
            s_provider_cache.emplace(kCoreMLProvider);
#else
            LogDebug << "MaaFW built without CoreML";
#endif
        }
        else if (name == "CUDAExecutionProvider") {
            s_provider_cache.emplace(MaaInferenceExecutionProvider_CUDA);
        }
        else if (name == "WebGpuExecutionProvider") {
            s_provider_cache.emplace(MaaInferenceExecutionProvider_WebGPU);
        }
        else {
            LogDebug << "unsupported provider" << VAR(name);
        }
    }

#ifdef MAA_WITH_NCNN
    s_provider_cache.emplace(MaaInferenceExecutionProvider_NCNN);
#endif

    LogInfo << VAR(s_provider_cache);
    return s_provider_cache;
}

bool ResourceMgr::set_inference_device(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogFunc << VAR_VOIDP(value) << VAR(val_size);

    if (val_size != sizeof(MaaInferenceDevice)) {
        LogError << "invalid size" << VAR(val_size);
        return false;
    }

    auto new_value = *reinterpret_cast<const MaaInferenceDevice*>(value);

    // never locked: it does not switch the engine (NCNN ignores it), applied on the next post as before
    std::unique_lock lock(inference_mutex_);

    inference_device_setted_ = false;
    inference_device_ = new_value;
    LogInfo << VAR(inference_device_);

    return true;
}

bool ResourceMgr::set_inference_execution_provider(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogFunc << VAR_VOIDP(value) << VAR(val_size);

    if (val_size != sizeof(MaaInferenceExecutionProvider)) {
        LogError << "invalid size" << VAR(val_size);
        return false;
    }

    auto new_value = *reinterpret_cast<const MaaInferenceExecutionProvider*>(value);

#ifndef MAA_WITH_NCNN
    if (new_value == MaaInferenceExecutionProvider_NCNN) {
        LogError << "MaaFW built without NCNN, NCNN is only available on Android" << VAR(new_value);
        return false;
    }
#endif

    std::unique_lock lock(inference_mutex_);

    // switching to / from NCNN or an active External backend changes the inference engine, refused once loading starts.
    // switching between onnxruntime providers keeps the old behavior: applied on the next post, to models not loaded yet
    auto is_non_ort_engine = [](MaaInferenceExecutionProvider ep) {
        return ep == MaaInferenceExecutionProvider_NCNN || ep == MaaInferenceExecutionProvider_External;
    };
    const bool current_non_ort = inference_device_setted_ ? active_non_ort_engine_ : is_non_ort_engine(inference_ep_);
    if (inference_locked_ && (current_non_ort || is_non_ort_engine(new_value)) && new_value != inference_ep_) {
        LogError << "switching between inference engines is not allowed once resource loading starts, call clear() or recreate the resource"
                 << VAR(inference_ep_) << VAR(new_value);
        return false;
    }

    inference_device_setted_ = false;
    inference_ep_ = new_value;
    LogInfo << VAR(inference_ep_);

    return true;
}

bool ResourceMgr::set_inference_backend(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogFunc << VAR_VOIDP(value) << VAR(val_size);

    if (!value || val_size == 0) {
        LogError << "External inference backend id must not be empty";
        return false;
    }

    std::string_view backend_view(reinterpret_cast<const char*>(value), static_cast<size_t>(val_size));
    if (!backend_view.empty() && backend_view.back() == '\0') {
        backend_view.remove_suffix(1);
    }
    if (!BackendPlugin::is_valid_backend_id(backend_view)) {
        LogError << "Invalid external inference backend id" << VAR(backend_view);
        return false;
    }

    std::unique_lock lock(inference_mutex_);
    const bool external_active =
        inference_device_setted_ ? active_non_ort_engine_ : (inference_ep_ == MaaInferenceExecutionProvider_External);
    if (inference_locked_ && external_active && backend_view != external_backend_id_) {
        LogError
            << "switching external inference backend is not allowed once resource loading starts, call clear() or recreate the resource"
            << VAR(external_backend_id_) << VAR(backend_view);
        return false;
    }

    external_backend_id_ = std::string(backend_view);
    if (inference_ep_ == MaaInferenceExecutionProvider_External) {
        inference_device_setted_ = false;
    }
    LogInfo << VAR(external_backend_id_);
    return true;
}

bool ResourceMgr::check_and_set_inference_device()
{
    std::unique_lock lock(inference_mutex_);

    if (inference_device_setted_) {
        return true;
    }

    bool ret = false;
    if (inference_ep_ == MaaInferenceExecutionProvider_NCNN) {
        // MaaInferenceDevice_CPU / Auto -> NCNN CPU
        ret = use_ncnn();
    }
    else if (inference_ep_ == MaaInferenceExecutionProvider_External) {
        ret = use_external_backend();
    }
    else if (inference_device_ == MaaInferenceDevice_CPU) {
        ret = use_cpu();
    }
    else {
        switch (inference_ep_) {
        case MaaInferenceExecutionProvider_Auto:
            ret = use_auto_ep();
            break;
        case MaaInferenceExecutionProvider_CPU:
            ret = use_cpu();
            break;
        case MaaInferenceExecutionProvider_DirectML:
            ret = use_directml();
            break;
        case kCoreMLProvider:
            ret = use_coreml();
            break;
        case MaaInferenceExecutionProvider_CUDA:
            ret = use_cuda();
            break;
        case MaaInferenceExecutionProvider_WebGPU:
            ret = use_webgpu();
            break;
        default:
            LogError << "invalid inference execution provider" << VAR(inference_ep_);
            ret = false;
            break;
        }
    }

    if (ret) {
        active_non_ort_engine_ =
            (inference_ep_ == MaaInferenceExecutionProvider_NCNN || inference_ep_ == MaaInferenceExecutionProvider_External);
    }
    else if (inference_ep_ == MaaInferenceExecutionProvider_NCNN) {
        // NCNN is bound to the packaged models, never fall back to onnxruntime
        LogError << "failed to use NCNN, the loading fails" << VAR(inference_device_);
        active_non_ort_engine_ = false;
    }
    else {
        LogWarn << "failed to use inference execution provider, fallback to CPU" << VAR(inference_ep_) << VAR(inference_device_);
        ret = use_cpu();
        active_non_ort_engine_ = false;
    }

    // Keep a successful CPU fallback for this resource instead of retrying the failed provider on every post.
    inference_device_setted_ = ret;
    LogInfo << "inference backend resolved" << VAR(inference_ep_) << VAR(external_backend_id_) << VAR(inference_device_) << VAR(ret);

    return ret;
}

bool ResourceMgr::use_auto_ep()
{
    const auto& providers = available_providers();
    if (providers.contains(MaaInferenceExecutionProvider_CUDA)) {
        return use_cuda();
    }
    else if (providers.contains(MaaInferenceExecutionProvider_DirectML)) {
        return use_directml();
    }
    else if (providers.contains(MaaInferenceExecutionProvider_WebGPU)) {
        return use_webgpu();
    }
    else if (providers.contains(kCoreMLProvider)) {
        return use_coreml();
    }
    else {
        return use_cpu();
    }
}

bool ResourceMgr::use_cpu()
{
    const bool inference_success = inference_res_.use_cpu();
    const bool ocr_success = ocr_res_.use_cpu();
    return inference_success && ocr_success;
}

bool ResourceMgr::use_directml()
{
    const auto& providers = available_providers();
    if (!providers.contains(MaaInferenceExecutionProvider_DirectML)) {
        LogWarn << "DirectML is not available";
        return false;
    }

    int device_id = 0;
    if (inference_device_ == MaaInferenceDevice_CPU) {
        LogError << "Invalid device: MaaInferenceDevice_CPU for DirectML";
        return false;
    }
    else if (inference_device_ == MaaInferenceDevice_Auto) {
        auto gpu_id = perfer_gpu();
        if (!gpu_id) {
            LogWarn << "No suitable inference GPU for DirectML";
            return false;
        }
        device_id = *gpu_id;
    }
    else if (inference_device_ >= MaaInferenceDevice_0) {
        device_id = inference_device_;
    }
    else {
        LogError << "invalid inference device" << VAR(inference_device_);
        return false;
    }

    if (!inference_res_.use_directml(device_id)) {
        return false;
    }
    return ocr_res_.use_directml(device_id);
}

bool ResourceMgr::use_coreml()
{
    LogWarn << "CoreML execution provider is deprecated and is no longer shipped. Use WebGPU instead";

    const auto& providers = available_providers();
    if (!providers.contains(kCoreMLProvider)) {
        LogError << "CoreML is not available";
        return false;
    }

    uint32_t coreml_flag = 0;
    if (inference_device_ == MaaInferenceDevice_CPU) {
        LogError << "Invalid device: MaaInferenceDevice_CPU for CoreML";
        return false;
    }
    else if (inference_device_ == MaaInferenceDevice_Auto) {
#ifdef MAA_WITH_COREML
        coreml_flag = COREMLFlags::COREML_FLAG_ONLY_ENABLE_DEVICE_WITH_ANE;
#endif
    }
    else if (inference_device_ >= MaaInferenceDevice_0) {
        coreml_flag = static_cast<uint32_t>(inference_device_);
    }
    else {
        LogError << "invalid inference device" << VAR(inference_device_);
        return false;
    }

    const bool inference_success = inference_res_.use_coreml(coreml_flag);
    const bool ocr_success = ocr_res_.use_coreml(coreml_flag);
    return inference_success && ocr_success;
}

bool ResourceMgr::use_cuda()
{
    const auto& providers = available_providers();
    if (!providers.contains(MaaInferenceExecutionProvider_CUDA)) {
        LogError << "CUDA is not available";
        return false;
    }

    int device_id = 0;
    if (inference_device_ == MaaInferenceDevice_CPU) {
        LogError << "Invalid device: MaaInferenceDevice_CPU for CUDA";
        return false;
    }
    else if (inference_device_ == MaaInferenceDevice_Auto) {
        // TODO
        device_id = 0;
    }
    else if (inference_device_ >= MaaInferenceDevice_0) {
        device_id = inference_device_;
    }
    else {
        LogError << "invalid inference device" << VAR(inference_device_);
        return false;
    }

    const bool inference_success = inference_res_.use_cuda(device_id);
    const bool ocr_success = ocr_res_.use_cuda(device_id);
    return inference_success && ocr_success;
}

bool ResourceMgr::use_webgpu()
{
    const auto& providers = available_providers();
    if (!providers.contains(MaaInferenceExecutionProvider_WebGPU)) {
        LogError << "WebGPU is not available";
        return false;
    }

    int device_id = 0;
    if (inference_device_ == MaaInferenceDevice_CPU) {
        LogError << "Invalid device: MaaInferenceDevice_CPU for WebGPU";
        return false;
    }
    else if (inference_device_ == MaaInferenceDevice_Auto) {
        device_id = 0;
    }
    else if (inference_device_ >= MaaInferenceDevice_0) {
        device_id = inference_device_;
    }
    else {
        LogError << "invalid inference device" << VAR(inference_device_);
        return false;
    }

    if (!inference_res_.use_webgpu(device_id)) {
        return false;
    }
    return ocr_res_.use_webgpu(device_id);
}

bool ResourceMgr::use_ncnn()
{
    // CPU only for now. other devices are refused rather than ignored, GPU ids are kept for a future vulkan backend
    if (inference_device_ != MaaInferenceDevice_CPU && inference_device_ != MaaInferenceDevice_Auto) {
        LogError << "NCNN only supports MaaInferenceDevice_CPU / MaaInferenceDevice_Auto for now" << VAR(inference_device_);
        return false;
    }

    // NN and OCR both run on ncnn, bound to the packaged ncnn models
    return inference_res_.use_ncnn() && ocr_res_.use_ncnn();
}

bool ResourceMgr::use_external_backend()
{
    if (external_backend_id_.empty()) {
        LogWarn << "External inference backend id is empty; set MaaResOption_InferenceBackend first";
        return false;
    }

    auto backend = BackendPlugin::get_or_load(external_backend_id_);
    if (!backend || !backend->ready()) {
        LogWarn << "External inference backend is not available" << VAR(external_backend_id_);
        return false;
    }

    const auto devices = backend->devices();
    if (devices.empty()) {
        LogWarn << "External inference backend reported no devices" << VAR(external_backend_id_);
        return false;
    }

    std::string target_device;
    bool probed = false;
    if (inference_device_ == MaaInferenceDevice_CPU) {
        if (std::ranges::find(devices, "CPU") == devices.end()) {
            LogWarn << "External inference backend reported no CPU device" << VAR(external_backend_id_) << VAR(devices);
            return false;
        }
        target_device = "CPU";
    }
    else if (inference_device_ == MaaInferenceDevice_Auto) {
        // Try the accelerator first, then whatever else the backend reports, with the portable CPU device last.
        // A device whose probe fails is skipped instead of being picked twice: devices.front() is usually the NPU
        // that just failed, the second probe then rejects the whole backend and the resource loses the accelerator
        // for every model, including the OCR ones the CPU device could serve.
        std::vector<std::string> ordered;
        ordered.reserve(devices.size());
        std::string cpu_device;
        for (const auto& device : devices) {
            if (device == "NPU") {
                ordered.emplace_back(device);
            }
            else if (device == "CPU") {
                cpu_device = device;
            }
            else {
                ordered.emplace_back(device);
            }
        }
        if (!cpu_device.empty()) {
            ordered.emplace_back(cpu_device);
        }

        for (const auto& device : ordered) {
            if (backend->device_unavailable(device) || !backend->probe(device)) {
                LogWarn << "External inference device is not usable, trying the next one" << VAR(external_backend_id_) << VAR(device);
                continue;
            }
            target_device = device;
            probed = true;
            break;
        }
        if (target_device.empty()) {
            LogWarn << "No external inference device passed its probe" << VAR(external_backend_id_) << VAR(devices);
            return false;
        }
    }
    else if (inference_device_ >= MaaInferenceDevice_0) {
        const size_t idx = static_cast<size_t>(inference_device_);
        if (idx >= devices.size()) {
            LogError << "Invalid external inference device index" << VAR(inference_device_) << VAR(devices);
            return false;
        }
        target_device = devices[idx];
    }
    else {
        LogError << "Invalid external inference device" << VAR(inference_device_);
        return false;
    }

    if (!probed && (backend->device_unavailable(target_device) || !backend->probe(target_device))) {
        LogWarn << "External backend device probe failed" << VAR(external_backend_id_) << VAR(target_device);
        return false;
    }

    LogInfo << "Using external inference backend" << VAR(external_backend_id_) << VAR(target_device);
    return inference_res_.use_external_backend(backend, target_device) && ocr_res_.use_external_backend(backend, target_device);
}

bool ResourceMgr::run_load(typename AsyncRunner<PostPathItem>::Id id, PostPathItem item)
{
    LogFunc << VAR(id) << VAR(static_cast<int>(item.type)) << VAR(item.path);

    json::value cb_detail = {
        { "res_id", id },
        { "path", path_to_utf8_string(item.path) },
        { "type", item.type },
        { "hash", get_hash() },
    };

    notifier_.notify(this, MaaMsg_Resource_Loading_Starting, cb_detail);
    json::array errors;
    bool success = false;

    if (!check_and_set_inference_device()) {
        // loading on would leave the models to a stale backend, i.e. a silent fallback from NCNN
        errors.emplace_back(json::object { { "code", "inference_backend_unavailable" } });
        LogError << "no usable inference backend, skip loading" << VAR(item.path);
        success = false;
    }
    else {
        switch (item.type) {
        case PostPathType::Bundle:
            success = load_bundle(item.path, errors);
            break;
        case PostPathType::OcrModel:
            success = load_ocr_model(item.path);
            break;
        case PostPathType::Pipeline:
            success = load_pipeline(item.path, errors);
            break;
        case PostPathType::Image:
            success = load_image(item.path);
            break;
        default:
            LogError << "Unknown PostPathType" << VAR(static_cast<int>(item.type));
            success = false;
            break;
        }
    }

    valid_ = success;
    cb_detail["hash"] = calc_hash();
    if (!success && errors.empty()) {
        std::error_code ec;
        bool exists = std::filesystem::exists(item.path, ec);
        errors.emplace_back(
            json::object {
                { "code", !ec && !exists ? "path_not_found" : "load_failed" },
                { "file", path_to_utf8_string(item.path) },
            });
    }
    cb_detail["status"] = static_cast<MaaStatus>(success ? MaaStatus_Succeeded : MaaStatus_Failed);
    cb_detail["errors"] = std::move(errors);
    {
        std::scoped_lock lock(load_details_mutex_);
        load_details_.insert_or_assign(id, cb_detail.as_object());
    }

    notifier_.notify(this, success ? MaaMsg_Resource_Loading_Succeeded : MaaMsg_Resource_Loading_Failed, cb_detail);

    return success;
}

bool ResourceMgr::load_bundle(const std::filesystem::path& path, json::array& errors)
{
    LogFunc << VAR(path);

    if (!std::filesystem::exists(path) || !std::filesystem::is_directory(path)) {
        LogError << "path not exists or not a directory" << VAR(path);
        return false;
    }

    if (!check_and_set_inference_device()) {
        LogError << "no usable inference backend" << VAR(path);
        return false;
    }

    paths_.emplace_back(path);

    using namespace path_literals;

    bool to_load = false;
    bool ret = true;
    if (auto jc_path = path / "default_pipeline.jsonc"_path; std::filesystem::exists(jc_path)) {
        to_load = true;
        ret &= default_pipeline_.load(jc_path);
    }
    else if (auto j_path = path / "default_pipeline.json"_path; std::filesystem::exists(j_path)) {
        to_load = true;
        ret &= default_pipeline_.load(j_path);
    }

    if (auto p = path / "pipeline"_path; std::filesystem::exists(p)) {
        to_load = true;
        ret &= pipeline_res_.load(p, default_pipeline_, &errors);
    }
    if (auto p = path / "model"_path / "ocr"_path; std::filesystem::exists(p)) {
        to_load = true;
        ret &= ocr_res_.lazy_load(p);
    }
    if (auto p = path / "model"_path / "classify"_path; std::filesystem::exists(p)) {
        to_load = true;
        ret &= inference_res_.lazy_load_classifier(p);
    }
    if (auto p = path / "model"_path / "detect"_path; std::filesystem::exists(p)) {
        to_load = true;
        ret &= inference_res_.lazy_load_detector(p);
    }
    if (auto p = path / "image"_path; std::filesystem::exists(p)) {
        to_load = true;
        ret &= template_res_.lazy_load(p);
    }

    LogInfo << VAR(path) << VAR(ret) << VAR(to_load);

    return to_load && ret;
}

bool ResourceMgr::load_ocr_model(const std::filesystem::path& path)
{
    LogFunc << VAR(path);

    if (!std::filesystem::exists(path) || !std::filesystem::is_directory(path)) {
        LogError << "path not exists or not a directory" << VAR(path);
        return false;
    }

    paths_.emplace_back(path);

    return ocr_res_.lazy_load(path);
}

bool ResourceMgr::load_pipeline(const std::filesystem::path& path, json::array& errors)
{
    LogFunc << VAR(path);

    if (!std::filesystem::exists(path)) {
        LogError << "path not exists" << VAR(path);
        return false;
    }

    paths_.emplace_back(path);

    if (std::filesystem::is_directory(path)) {
        return pipeline_res_.load(path, default_pipeline_, &errors);
    }

    return pipeline_res_.load_file(path, default_pipeline_, &errors);
}

bool ResourceMgr::load_image(const std::filesystem::path& path)
{
    LogFunc << VAR(path);

    if (!std::filesystem::exists(path)) {
        LogError << "path not exists" << VAR(path);
        return false;
    }

    paths_.emplace_back(path);

    if (std::filesystem::is_directory(path)) {
        return template_res_.lazy_load(path);
    }

    return template_res_.load_file(path);
}

bool ResourceMgr::check_stop()
{
    if (!need_to_stop_) {
        return true;
    }

    if (running()) {
        LogError << "stopping, ignore new post";
        return false;
    }

    need_to_stop_ = false;
    return true;
}

std::optional<json::object> ResourceMgr::get_default_recognition_param(const std::string& reco_type) const
{
    using namespace MAA_RES_NS::Recognition;

    auto type_iter = kTypeMap.find(reco_type);
    if (type_iter == kTypeMap.end()) {
        LogError << "recognition type not found" << VAR(reco_type);
        return std::nullopt;
    }

    Type type = type_iter->second;
    Param param;

    switch (type) {
    case Type::DirectHit:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::DirectHitParam>(type);
        break;
    case Type::TemplateMatch:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::TemplateMatcherParam>(type);
        break;
    case Type::FeatureMatch:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::FeatureMatcherParam>(type);
        break;
    case Type::ColorMatch:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::ColorMatcherParam>(type);
        break;
    case Type::OCR:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::OCRerParam>(type);
        break;
    case Type::NeuralNetworkClassify:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::NeuralNetworkClassifierParam>(type);
        break;
    case Type::NeuralNetworkDetect:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::NeuralNetworkDetectorParam>(type);
        break;
    case Type::And:
        param = default_pipeline_.get_recognition_param<std::shared_ptr<AndParam>>(type);
        break;
    case Type::Or:
        param = default_pipeline_.get_recognition_param<std::shared_ptr<OrParam>>(type);
        break;
    case Type::Custom:
        param = default_pipeline_.get_recognition_param<MAA_VISION_NS::CustomRecognitionParam>(type);
        break;
    default:
        LogError << "invalid recognition type" << VAR(reco_type) << VAR(static_cast<int>(type));
        return std::nullopt;
    }

    auto reco = PipelineDumper::dump_reco(type, param);
    return reco.to_json().as_object().at("param").as_object();
}

std::optional<json::object> ResourceMgr::get_default_action_param(const std::string& action_type) const
{
    using namespace MAA_RES_NS::Action;

    auto type_iter = kTypeMap.find(action_type);
    if (type_iter == kTypeMap.end()) {
        LogError << "action type not found" << VAR(action_type);
        return std::nullopt;
    }

    Type type = type_iter->second;
    Param param;

    switch (type) {
    case Type::DoNothing:
        param = std::monostate { };
        break;
    case Type::Click:
        param = default_pipeline_.get_action_param<ClickParam>(type);
        break;
    case Type::LongPress:
        param = default_pipeline_.get_action_param<LongPressParam>(type);
        break;
    case Type::Swipe:
        param = default_pipeline_.get_action_param<SwipeParam>(type);
        break;
    case Type::MultiSwipe:
        param = default_pipeline_.get_action_param<MultiSwipeParam>(type);
        break;
    case Type::TouchDown:
    case Type::TouchMove:
        param = default_pipeline_.get_action_param<TouchParam>(type);
        break;
    case Type::TouchUp:
        param = default_pipeline_.get_action_param<TouchUpParam>(type);
        break;
    case Type::ClickKey:
        param = default_pipeline_.get_action_param<ClickKeyParam>(type);
        break;
    case Type::LongPressKey:
        param = default_pipeline_.get_action_param<LongPressKeyParam>(type);
        break;
    case Type::KeyDown:
    case Type::KeyUp:
        param = default_pipeline_.get_action_param<KeyParam>(type);
        break;
    case Type::InputText:
        param = default_pipeline_.get_action_param<InputTextParam>(type);
        break;
    case Type::BindTarget:
        param = default_pipeline_.get_action_param<BindTargetParam>(type);
        break;
    case Type::StartApp:
    case Type::StopApp:
        param = default_pipeline_.get_action_param<AppParam>(type);
        break;
    case Type::Scroll:
        param = default_pipeline_.get_action_param<ScrollParam>(type);
        break;
    case Type::StopTask:
        param = std::monostate { };
        break;
    case Type::Command:
        param = default_pipeline_.get_action_param<CommandParam>(type);
        break;
    case Type::Shell:
        param = default_pipeline_.get_action_param<ShellParam>(type);
        break;
    case Type::Screencap:
        param = default_pipeline_.get_action_param<ScreencapParam>(type);
        break;
    case Type::Custom:
        param = default_pipeline_.get_action_param<CustomParam>(type);
        break;
    default:
        LogError << "invalid action type" << VAR(action_type) << VAR(static_cast<int>(type));
        return std::nullopt;
    }

    auto act = PipelineDumper::dump_act(type, param);
    return act.to_json().as_object().at("param").as_object();
}

MAA_RES_NS_END
