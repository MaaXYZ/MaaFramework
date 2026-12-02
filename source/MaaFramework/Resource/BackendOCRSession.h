#pragma once

#include <array>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#endif

#include "Common/Conf.h"
#include "MaaUtils/NoWarningCVMat.hpp"

MAA_SUPPRESS_CV_WARNINGS_BEGIN
#include "fastdeploy/vision/ocr/ppocr/det_postprocessor.h"
MAA_SUPPRESS_CV_WARNINGS_END

#include "Backend/BackendPlugin.h"
#include "Vision/OCRSession.h"

MAA_RES_NS_BEGIN

class BackendOCRSession : public MAA_VISION_NS::OCRSession
{
public:
    static std::shared_ptr<BackendOCRSession>
        create(std::shared_ptr<BackendPlugin> backend, const std::filesystem::path& dir, std::string device_id);

    virtual ~BackendOCRSession() override;

public:
    virtual std::optional<MAA_VISION_NS::OCRDetRecResult> det_and_rec(const cv::Mat& image) override;

    virtual std::optional<MAA_VISION_NS::OCRRecResult> rec(const cv::Mat& image) override;

    virtual std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> batch_rec(const std::vector<cv::Mat>& images) override;

private:
    struct BucketSize
    {
        int width = 0;
        int height = 0;

        bool operator<(const BucketSize& rhs) const noexcept { return width != rhs.width ? width < rhs.width : height < rhs.height; }
    };

    BackendOCRSession(std::shared_ptr<BackendPlugin> backend, std::filesystem::path dir, std::string device_id);

    bool load();
    bool load_keys(const std::filesystem::path& path);
    MaaBackendSessionHandle
        compile_ocr_session(const std::filesystem::path& model_path, const std::array<int64_t, 4>& shape, std::string& out_device) const;
    MaaBackendSessionHandle get_or_create_det_session(const BucketSize* static_bucket, std::string& out_device);
    MaaBackendSessionHandle get_or_create_rec_session(int static_width, std::string& out_device);
    void release_sessions(bool abandon = false);
    bool switch_to_cpu_locked(std::string_view reason);

    std::optional<std::vector<std::array<int, 8>>> detect_locked(const cv::Mat& bgr);
    std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> rec_batch_dynamic_locked(const std::vector<const cv::Mat*>& images);
    std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> rec_batch_locked(const std::vector<const cv::Mat*>& images);
    std::optional<MAA_VISION_NS::OCRRecResult> rec_single_static(const cv::Mat& bgr);

    std::shared_ptr<BackendPlugin> backend_;
    std::filesystem::path dir_;
    std::string device_id_;
    bool use_static_buckets_ = false;

    std::filesystem::path det_path_;
    std::filesystem::path rec_path_;
    bool has_det_ = false;
    std::vector<std::string> labels_;

    fastdeploy::vision::ocr::DBDetectorPostprocessor det_postprocessor_;

    std::mutex mutex_;
    MaaBackendSessionHandle det_dynamic_ = 0;
    MaaBackendSessionHandle rec_dynamic_ = 0;
    std::map<BucketSize, MaaBackendSessionHandle> det_buckets_;
    std::map<int, MaaBackendSessionHandle> rec_buckets_;
    MaaBackendOutputBuffer output_buf_ { };
};

MAA_RES_NS_END
