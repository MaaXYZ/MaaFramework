#include "BackendInferenceSession.h"

#include <algorithm>
#include <array>
#include <cstring>

#include <meojson/json.hpp>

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
    std::string& out_err) const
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
    if ((backend_->manifest().capabilities & MAA_BACKEND_CAP_MODEL_INTROSPECTION) == 0 || !api.session_input_shape
        || !api.session_metadata) {
        LogError << "Backend lacks model_introspection capability required by InferenceSession" << VAR(backend_->manifest().backend_id);
        return false;
    }

    std::string err_msg;
    if (!create_handle_on_device(device_id_, nullptr, 0, exec_device_, err_msg)) {
        LogWarn << "Backend session_create failed" << VAR(model_path_) << VAR(device_id_) << VAR(err_msg);
        if (!can_fallback_to_cpu(backend_, device_id_)) {
            return false;
        }
        backend_->mark_device_unavailable(device_id_, err_msg);
        device_id_ = "CPU";
        using_fallback_cpu_ = true;
        if (!create_handle_on_device(device_id_, nullptr, 0, exec_device_, err_msg)) {
            LogError << "Backend CPU fallback session_create failed" << VAR(model_path_) << VAR(err_msg);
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
    input_shape_.resize(rank);
    if (rank > 0) {
        size_t out_rank = rank;
        st = api.session_input_shape(handle_, input_shape_.data(), &out_rank, err_buf.data(), err_buf.size());
        if (st != MAA_BACKEND_OK) {
            LogError << "Failed to read session input shape" << VAR(model_path_) << VAR(err_buf.data());
            return false;
        }
    }

    size_t meta_size = 0;
    st = api.session_metadata(handle_, nullptr, &meta_size, err_buf.data(), err_buf.size());
    if ((st == MAA_BACKEND_ERR_BUFFER_TOO_SMALL || st == MAA_BACKEND_OK) && meta_size > 1) {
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

bool BackendInferenceSession::try_fallback_cpu() const
{
    if (using_fallback_cpu_ || !can_fallback_to_cpu(backend_, device_id_)) {
        return false;
    }
    const auto& api = backend_->api();
    backend_->mark_device_unavailable(device_id_, "runtime inference failure");
    if (handle_ != 0 && api.session_release) {
        api.session_release(handle_, 1);
        handle_ = 0;
    }

    device_id_ = "CPU";
    using_fallback_cpu_ = true;

    std::string err_msg;
    if (!create_handle_on_device(
            device_id_,
            input_shape_.empty() ? nullptr : input_shape_.data(),
            input_shape_.size(),
            exec_device_,
            err_msg)) {
        LogError << "Failed to create fallback CPU session" << VAR(model_path_) << VAR(err_msg);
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
    MaaBackendTensorView view {
        .data = input.data(),
        .element_count = input.size(),
        .shape = input_shape_.data(),
        .rank = input_shape_.size(),
    };

    std::array<char, 512> err_buf { };
    MaaBackendStatus st = api.session_infer(handle_, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
    if (st != MAA_BACKEND_OK) {
        LogWarn << "Backend inference failed" << VAR(model_path_) << VAR(device_id_) << VAR(err_buf.data());
        if (try_fallback_cpu()) {
            std::memset(err_buf.data(), 0, err_buf.size());
            st = api.session_infer(handle_, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
        }
        if (st != MAA_BACKEND_OK) {
            LogError << "Backend inference failed after fallback" << VAR(model_path_) << VAR(err_buf.data());
            return std::nullopt;
        }
    }

    MAA_VISION_NS::InferenceOutput output;
    output.shape.assign(output_buf_.shape, output_buf_.shape + output_buf_.rank);
    if (output_buf_.element_count > 0 && output_buf_.data) {
        output.data.assign(output_buf_.data, output_buf_.data + output_buf_.element_count);
    }
    return output;
}

MAA_RES_NS_END
