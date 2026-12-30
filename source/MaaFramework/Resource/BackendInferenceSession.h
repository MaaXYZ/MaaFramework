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
        std::string& out_err) const;
    bool init_session();
    bool try_fallback_cpu() const;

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
