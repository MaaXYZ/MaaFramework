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

// OCRSession on top of the generic MaaBackendApi C ABI.
//
// Locking: mutex_ guards this session's handles and bucket maps. The host's shared GPU lock (#1591) is deliberately
// not taken here - it protects ONNXRuntime/DirectML driver state, not a plugin's runtime - and BackendPlugin is
// shared per backend id across resources, so concurrent sessions serialize inside the backend. session_infer is
// therefore called with caller_holds_lock = 0; see BackendInferenceSession.h for the full contract.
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
    // out_status reports why a compile failed: only a device-level status may trip the backend circuit breaker, and a
    // model that this device cannot compile must not disable it for the rest of the process.
    MaaBackendSessionHandle compile_ocr_session(
        const std::filesystem::path& model_path,
        const std::array<int64_t, 4>& shape,
        std::string& out_device,
        MaaBackendStatus& out_status) const;
    // out_status, when given, receives why a compile failed so the caller can decide whether the device breaker may
    // be tripped. A cache hit reports MAA_BACKEND_OK.
    MaaBackendSessionHandle
        get_or_create_det_session(const BucketSize* static_bucket, std::string& out_device, MaaBackendStatus* out_status = nullptr);
    MaaBackendSessionHandle
        get_or_create_rec_session(int static_width, std::string& out_device, MaaBackendStatus* out_status = nullptr);
    void release_sessions(bool abandon = false);
    // Moves this session onto the backend's "CPU" device. failure_status decides whether the device is also put on the
    // process-wide breaker, so every infer / compile site must pass the status it actually got.
    bool switch_to_cpu_locked(std::string_view reason, MaaBackendStatus failure_status);

    std::optional<std::vector<std::array<int, 8>>> detect_locked(const cv::Mat& bgr);
    std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> rec_batch_dynamic_locked(const std::vector<const cv::Mat*>& images);
    std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> rec_batch_locked(const std::vector<const cv::Mat*>& images);
    // out_status reports the failing MaaBackendStatus so the caller can tell a device-level failure from one that
    // only concerns this crop, and keep it out of the process-wide circuit breaker.
    std::optional<MAA_VISION_NS::OCRRecResult> rec_single_static(const cv::Mat& bgr, MaaBackendStatus* out_status);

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
