#include "BackendInferenceSession.h"

#include <algorithm>
#include <array>
#include <cstring>

#include <meojson/json.hpp>

#include "Backend/BackendTensorCheck.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_RES_NS_BEGIN

namespace
{

bool can_fallback_to_cpu(const std::shared_ptr<BackendPlugin>& backend, std::string_view device_id)
{
    if (device_id == "CPU") {
        return false;
    }
    const auto devices = backend->devices();
    return std::ranges::find(devices, "CPU") != devices.end();
}

// Which failures describe the device instead of the model put on it is BackendPlugin::is_device_health_failure: the
// backend circuit breaker is process-wide and lasts for the whole run, so only those may trip it.

// Metadata is a JSON string the backend chooses the size of; the host copies it verbatim, so it needs a limit of its
// own. No model shipped with MaaFW comes close to this.
constexpr size_t kMaxMetadataBytes = 1ull << 20ull;

} // namespace

std::shared_ptr<BackendInferenceSession> BackendInferenceSession::create(
    std::shared_ptr<BackendPlugin> backend,
    const std::filesystem::path& path,
    std::string device_id,
    std::string cache_subdir)
{
    if (!backend || !backend->ready()) {
        LogError << "BackendPlugin is not ready" << VAR(path);
        return nullptr;
    }

    auto session = std::shared_ptr<BackendInferenceSession>(
        new BackendInferenceSession(std::move(backend), path, std::move(device_id), std::move(cache_subdir)));
    if (!session->init_session()) {
        return nullptr;
    }
    return session;
}

BackendInferenceSession::BackendInferenceSession(
    std::shared_ptr<BackendPlugin> backend,
    std::filesystem::path model_path,
    std::string device_id,
    std::string cache_subdir)
    : backend_(std::move(backend))
    , model_path_(std::move(model_path))
    , cache_subdir_(std::move(cache_subdir))
    , device_id_(std::move(device_id))
{
}

BackendInferenceSession::~BackendInferenceSession()
{
    std::lock_guard lock(mutex_);
    if (backend_ && backend_->ready()) {
        const auto& api = backend_->api();
        if (api.output_free) {
            api.output_free(&output_buf_);
        }
        if (handle_ != 0 && api.session_release) {
            api.session_release(handle_, 0);
            handle_ = 0;
        }
    }
}

std::string BackendInferenceSession::exec_device() const
{
    std::lock_guard lock(mutex_);
    return exec_device_;
}

bool BackendInferenceSession::create_handle_on_device(
    const std::string& target_device,
    const int64_t* input_shape,
    size_t rank,
    std::string& out_exec_device,
    std::string& out_err,
    MaaBackendStatus& out_status) const
{
    const auto& api = backend_->api();
    const std::string model_utf8 = MAA_NS::path_to_utf8_string(model_path_);
    std::array<char, 128> exec_buf { };
    std::array<char, 512> err_buf { };

    MaaBackendSessionHandle new_handle = 0;
    const MaaBackendStatus st = api.session_create(
        model_utf8.c_str(),
        target_device.c_str(),
        cache_subdir_.c_str(),
        input_shape,
        rank,
        &new_handle,
        exec_buf.data(),
        exec_buf.size(),
        err_buf.data(),
        err_buf.size());
    out_status = st;
    if (st != MAA_BACKEND_OK || new_handle == 0) {
        out_err = err_buf.data();
        return false;
    }

    handle_ = new_handle;
    out_exec_device = exec_buf.data();
    out_err.clear();
    return true;
}

bool BackendInferenceSession::init_session()
{
    const auto& api = backend_->api();
    // Not a convenience check: NeuralNetworkClassifier and NeuralNetworkDetector resize their input from
    // input_shape(), so a backend that cannot report the resolved NCHW shape cannot serve an NN model at all, and
    // failing here is the only place the reason is still legible. OCR passes its own shape and does not need it.
    if ((backend_->manifest().capabilities & MAA_BACKEND_CAP_MODEL_INTROSPECTION) == 0 || !api.session_input_shape
        || !api.session_metadata) {
        LogError << "Backend lacks model_introspection, which NN models require to resolve their input shape; OCR and"
                    " other explicit-shape callers can still use this backend"
                 << VAR(backend_->manifest().backend_id);
        return false;
    }

    std::string err_msg;
    MaaBackendStatus status = MAA_BACKEND_OK;
    if (!create_handle_on_device(device_id_, nullptr, 0, exec_device_, err_msg, status)) {
        LogWarn << "Backend session_create failed" << VAR(model_path_) << VAR(device_id_) << VAR(static_cast<int>(status))
                << VAR(err_msg);
        if (!can_fallback_to_cpu(backend_, device_id_)) {
            return false;
        }
        // A model this device cannot compile is the model's problem: only a device-level status may disable the
        // device for the whole process. The session still moves to CPU, which is the fallback the caller asked for.
        if (BackendPlugin::is_device_health_failure(status)) {
            backend_->mark_device_unavailable(device_id_, err_msg);
        }
        device_id_ = "CPU";
        using_fallback_cpu_ = true;
        if (!create_handle_on_device(device_id_, nullptr, 0, exec_device_, err_msg, status)) {
            LogError << "Backend CPU fallback session_create failed" << VAR(model_path_) << VAR(static_cast<int>(status)) << VAR(err_msg);
            return false;
        }
    }

    std::array<char, 512> err_buf { };
    size_t rank = 0;
    MaaBackendStatus st = api.session_input_shape(handle_, nullptr, &rank, err_buf.data(), err_buf.size());
    if (st != MAA_BACKEND_ERR_BUFFER_TOO_SMALL && st != MAA_BACKEND_OK) {
        LogError << "Failed to query session input shape rank" << VAR(model_path_) << VAR(err_buf.data());
        return false;
    }
    // rank comes from the backend and sizes the host's own vector, so it is checked before it reaches resize().
    if (!backend_rank_valid(rank)) {
        LogError << "Backend reported an input shape rank beyond the ABI limit" << VAR(model_path_) << VAR(rank);
        return false;
    }
    input_shape_.resize(rank);
    if (rank > 0) {
        size_t out_rank = rank;
        st = api.session_input_shape(handle_, input_shape_.data(), &out_rank, err_buf.data(), err_buf.size());
        if (st != MAA_BACKEND_OK) {
            LogError << "Failed to read session input shape" << VAR(model_path_) << VAR(err_buf.data());
            return false;
        }
        // A dynamic dimension is reported as 0; run() replaces it with the real tensor size. Anything else negative
        // is not a shape the host can describe back to the backend.
        for (const auto dim : input_shape_) {
            if (dim < 0) {
                LogError << "Backend reported a negative input dimension" << VAR(model_path_) << VAR(input_shape_);
                return false;
            }
        }
    }

    size_t meta_size = 0;
    st = api.session_metadata(handle_, nullptr, &meta_size, err_buf.data(), err_buf.size());
    if ((st == MAA_BACKEND_ERR_BUFFER_TOO_SMALL || st == MAA_BACKEND_OK) && meta_size > 1) {
        if (meta_size > kMaxMetadataBytes) {
            LogError << "Backend metadata is implausibly large" << VAR(model_path_) << VAR(meta_size);
            return false;
        }
        std::string meta_json(meta_size, '\0');
        size_t out_size = meta_size;
        st = api.session_metadata(handle_, meta_json.data(), &out_size, err_buf.data(), err_buf.size());
        if (st == MAA_BACKEND_OK) {
            if (!meta_json.empty() && meta_json.back() == '\0') {
                meta_json.pop_back();
            }
            if (auto parsed = json::parse(meta_json); parsed && parsed->is_object()) {
                for (const auto& [k, v] : parsed->as_object()) {
                    if (v.is_string()) {
                        metadata_.emplace(k, v.as_string());
                    }
                }
            }
        }
    }

    LogInfo << "Created backend inference session" << VAR(model_path_) << VAR(exec_device_) << VAR(input_shape_) << VAR(metadata_.size());
    return true;
}

bool BackendInferenceSession::try_fallback_cpu(MaaBackendStatus failure_status) const
{
    if (using_fallback_cpu_ || !can_fallback_to_cpu(backend_, device_id_)) {
        return false;
    }
    const auto& api = backend_->api();
    // An inference the backend started and lost is what the device breaker exists for (driver reset, wedged NPU).
    // A rejected argument or an unsupported model belongs to this session only; tripping a process-wide breaker for it
    // would move every unrelated session off a healthy device.
    if (failure_status != MAA_BACKEND_ERR_INVALID_ARG && failure_status != MAA_BACKEND_ERR_NOT_SUPPORTED) {
        backend_->mark_device_unavailable(device_id_, "runtime inference failure");
    }
    if (handle_ != 0 && api.session_release) {
        api.session_release(handle_, 1);
        handle_ = 0;
    }

    device_id_ = "CPU";
    using_fallback_cpu_ = true;

    std::string err_msg;
    MaaBackendStatus status = MAA_BACKEND_OK;
    if (!create_handle_on_device(
            device_id_,
            input_shape_.empty() ? nullptr : input_shape_.data(),
            input_shape_.size(),
            exec_device_,
            err_msg,
            status)) {
        LogError << "Failed to create fallback CPU session" << VAR(model_path_) << VAR(static_cast<int>(status)) << VAR(err_msg);
        return false;
    }
    LogWarn << "Fell back to backend CPU session" << VAR(model_path_) << VAR(exec_device_);
    return true;
}

std::optional<MAA_VISION_NS::InferenceOutput> BackendInferenceSession::run(const std::vector<float>& input) const
{
    std::lock_guard lock(mutex_);
    if (!backend_ || !backend_->ready() || handle_ == 0) {
        return std::nullopt;
    }

    const auto& api = backend_->api();

    // The view has to describe the tensor actually handed over. input_shape_ comes from model introspection and keeps
    // a dynamic dimension at 0, and a backend that binds by shape rejects that: MaaOpenVino answers
    // MAA_BACKEND_ERR_INVALID_ARG for any non-positive dimension, so the introspection mask never reaches it.
    // One dimension is recoverable from the element count; when several are open there is nothing honest to report.
    std::vector<int64_t> shape = input_shape_;
    if (!shape.empty()) {
        size_t dynamic_index = 0;
        size_t dynamic_count = 0;
        size_t fixed = 1;
        for (size_t i = 0; i < shape.size(); ++i) {
            if (shape[i] > 0) {
                fixed *= static_cast<size_t>(shape[i]);
            }
            else {
                dynamic_index = i;
                ++dynamic_count;
            }
        }
        if (dynamic_count == 1 && fixed > 0 && input.size() % fixed == 0) {
            shape[dynamic_index] = static_cast<int64_t>(input.size() / fixed);
        }
        else if (dynamic_count > 0) {
            LogError << "Cannot resolve a runtime shape for a model with several dynamic dimensions" << VAR(model_path_)
                     << VAR(input_shape_) << VAR(input.size());
            return std::nullopt;
        }

        size_t expected = 0;
        if (!backend_dims_product(shape.data(), shape.size(), expected) || expected != input.size()) {
            LogError << "input tensor does not match the session input shape" << VAR(model_path_) << VAR(input_shape_)
                     << VAR(input.size()) << VAR(expected);
            return std::nullopt;
        }
    }
    else {
        LogDebug << "Backend reported no input dimensions, passing the element count only" << VAR(model_path_);
    }

    const MaaBackendTensorView view {
        .data = input.data(),
        .element_count = input.size(),
        .shape = shape.data(),
        .rank = shape.size(),
    };

    std::array<char, 512> err_buf { };
    MaaBackendStatus st = api.session_infer(handle_, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
    if (st != MAA_BACKEND_OK) {
        LogWarn << "Backend inference failed" << VAR(model_path_) << VAR(device_id_) << VAR(static_cast<int>(st)) << VAR(err_buf.data());
        if (try_fallback_cpu(st)) {
            std::memset(err_buf.data(), 0, err_buf.size());
            st = api.session_infer(handle_, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
        }
        if (st != MAA_BACKEND_OK) {
            LogError << "Backend inference failed after fallback" << VAR(model_path_) << VAR(err_buf.data());
            return std::nullopt;
        }
    }

    // Everything below is a shape the backend chose, so it bounds the copies instead of trusting them.
    size_t out_count = 0;
    if (!backend_output_consistent(output_buf_, out_count)) {
        LogError << "Backend returned an output that does not describe itself" << VAR(model_path_) << VAR(output_buf_.rank)
                 << VAR(output_buf_.element_count) << VAR(output_buf_.capacity);
        return std::nullopt;
    }

    MAA_VISION_NS::InferenceOutput output;
    output.shape.assign(output_buf_.shape, output_buf_.shape + output_buf_.rank);
    output.data.assign(output_buf_.data, output_buf_.data + out_count);
    return output;
}

MAA_RES_NS_END
