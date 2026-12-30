#pragma once

#include <memory>

#include "Common/Conf.h"
#include "InferenceContext.h"
#include "Vision/OCRSession.h"

namespace fastdeploy
{
namespace vision::ocr
{
class DBDetector;
class Recognizer;
}

namespace pipeline
{
class PPOCRv4;
}
}

MAA_RES_NS_BEGIN

// fastdeploy PP-OCR (onnxruntime backend)
class FastDeployOCRSession : public MAA_VISION_NS::OCRSession
{
public:
    // deter / ocrer may be null (rec-only model)
    FastDeployOCRSession(
        std::shared_ptr<fastdeploy::vision::ocr::DBDetector> deter,
        std::shared_ptr<fastdeploy::vision::ocr::Recognizer> recer,
        std::shared_ptr<fastdeploy::pipeline::PPOCRv4> ocrer);

    virtual ~FastDeployOCRSession() override = default;

public:
    virtual std::optional<MAA_VISION_NS::OCRDetRecResult> det_and_rec(const cv::Mat& image) override;
    virtual std::optional<cv::Size> batch_det_shape(const cv::Size& image_size) const override;
    virtual std::optional<std::vector<MAA_VISION_NS::OCRDetRecResult>> batch_det_and_rec(const std::vector<cv::Mat>& images) override;
    virtual std::optional<MAA_VISION_NS::OCRRecResult> rec(const cv::Mat& image) override;
    virtual std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> batch_rec(const std::vector<cv::Mat>& images) override;

private:
    bool is_ocrer_ready() const;
    bool is_recer_ready() const;
    bool has_uniform_batch_det_shape(const std::vector<cv::Mat>& images) const;

    static bool is_valid_image(const cv::Mat& image);
    static bool is_valid_batch(const std::vector<cv::Mat>& images);

    template <typename InputSize, typename PredictFn>
    static bool invoke_predict(const char* operation, const InputSize& input_size, PredictFn&& predict);

    const InferenceContext context_;
    std::shared_ptr<fastdeploy::vision::ocr::DBDetector> deter_;
    std::shared_ptr<fastdeploy::vision::ocr::Recognizer> recer_;
    std::shared_ptr<fastdeploy::pipeline::PPOCRv4> ocrer_;
};

MAA_RES_NS_END
