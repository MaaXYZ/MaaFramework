#include "FastDeployOCRSession.h"

#include <algorithm>
#include <cmath>

#include <onnxruntime/onnxruntime_cxx_api.h>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#endif

MAA_SUPPRESS_CV_WARNINGS_BEGIN
#include "fastdeploy/vision/ocr/ppocr/dbdetector.h"
#include "fastdeploy/vision/ocr/ppocr/ppocr_v4.h"
#include "fastdeploy/vision/ocr/ppocr/recognizer.h"
MAA_SUPPRESS_CV_WARNINGS_END

#include "MaaUtils/Logger.h"

MAA_RES_NS_BEGIN

FastDeployOCRSession::FastDeployOCRSession(
    std::shared_ptr<fastdeploy::vision::ocr::DBDetector> deter,
    std::shared_ptr<fastdeploy::vision::ocr::Recognizer> recer,
    std::shared_ptr<fastdeploy::pipeline::PPOCRv4> ocrer)
    : context_(
          (deter && deter->runtime_option.device != fastdeploy::Device::CPU)
          || (recer && recer->runtime_option.device != fastdeploy::Device::CPU))
    , deter_(std::move(deter))
    , recer_(std::move(recer))
    , ocrer_(std::move(ocrer))
{
}

std::optional<MAA_VISION_NS::OCRDetRecResult> FastDeployOCRSession::det_and_rec(const cv::Mat& image)
{
    auto lock = context_.lock();

    if (!is_ocrer_ready() || !is_valid_image(image)) {
        return std::nullopt;
    }

    fastdeploy::vision::OCRResult ocr_result;
    if (!invoke_predict("PPOCRv4::Predict", image.size(), [&] { return ocrer_->Predict(image, &ocr_result); })) {
        return std::nullopt;
    }

    return MAA_VISION_NS::OCRDetRecResult {
        .boxes = std::move(ocr_result.boxes),
        .texts = std::move(ocr_result.text),
        .scores = std::move(ocr_result.rec_scores),
    };
}

std::optional<cv::Size> FastDeployOCRSession::batch_det_shape(const cv::Size& image_size) const
{
    auto lock = context_.lock();

    if (!deter_ || !ocrer_ || image_size.width <= 0 || image_size.height <= 0 || !deter_->Initialized() || deter_->NumInputsOfRuntime() != 1
        || deter_->NumOutputsOfRuntime() != 1) {
        return std::nullopt;
    }
    const auto input = deter_->InputInfoOfRuntime(0);
    if (input.shape.size() != 4 || input.shape[0] >= 0) {
        return std::nullopt;
    }
    const auto output = deter_->OutputInfoOfRuntime(0);
    if (output.shape.size() != 4 || output.shape[0] >= 0) {
        return std::nullopt;
    }

    const auto& preprocessor = deter_->GetPreprocessor();
    if (preprocessor.GetStaticShapeInfer()) {
        const auto shape = preprocessor.GetDetImageShape();
        if (shape.size() != 3 || shape[1] <= 0 || shape[2] <= 0) {
            return std::nullopt;
        }
        return cv::Size(shape[2], shape[1]);
    }

    const int max_side_len = preprocessor.GetMaxSideLen();
    if (max_side_len <= 0) {
        return std::nullopt;
    }

    // Match DBDetectorPreprocessor::OcrDetectorGetInfo, including float truncation before rounding.
    const int width = image_size.width;
    const int height = image_size.height;
    float ratio = 1.f;
    if (std::max(width, height) > max_side_len) {
        ratio = height > width ? float(max_side_len) / float(height) : float(max_side_len) / float(width);
    }
    int resize_height = int(float(height) * ratio);
    int resize_width = int(float(width) * ratio);
    resize_height = std::max(int(std::round(float(resize_height) / 32) * 32), 32);
    resize_width = std::max(int(std::round(float(resize_width) / 32) * 32), 32);
    return cv::Size(resize_width, resize_height);
}

std::optional<std::vector<MAA_VISION_NS::OCRDetRecResult>> FastDeployOCRSession::batch_det_and_rec(const std::vector<cv::Mat>& images)
{
    auto lock = context_.lock();

    if (!is_ocrer_ready() || !is_valid_batch(images) || !has_uniform_batch_det_shape(images)) {
        return std::nullopt;
    }

    // PPOCR batches detection across images, but keeps recognition crops and their padding inside each ROI.
    // Equal detector shapes also prevent its preprocessor from padding an ROI to another ROI's dimensions.
    std::vector<fastdeploy::vision::OCRResult> ocr_results;
    if (!invoke_predict("PPOCRv4::BatchPredict", images.size(), [&] { return ocrer_->BatchPredict(images, &ocr_results); })) {
        return std::nullopt;
    }
    if (ocr_results.size() != images.size()) {
        LogError << "Bad batch ocr result size" << VAR(images.size()) << VAR(ocr_results.size());
        return std::nullopt;
    }

    std::vector<MAA_VISION_NS::OCRDetRecResult> results;
    results.reserve(ocr_results.size());
    for (auto& result : ocr_results) {
        results.emplace_back(
            MAA_VISION_NS::OCRDetRecResult {
                .boxes = std::move(result.boxes),
                .texts = std::move(result.text),
                .scores = std::move(result.rec_scores),
            });
    }
    return results;
}

std::optional<MAA_VISION_NS::OCRRecResult> FastDeployOCRSession::rec(const cv::Mat& image)
{
    auto lock = context_.lock();

    if (!is_recer_ready() || !is_valid_image(image)) {
        return std::nullopt;
    }

    std::string text;
    float score = 0;
    if (!invoke_predict("Recognizer::Predict", image.size(), [&] { return recer_->Predict(image, &text, &score); })) {
        return std::nullopt;
    }
    return MAA_VISION_NS::OCRRecResult { std::move(text), score };
}

std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> FastDeployOCRSession::batch_rec(const std::vector<cv::Mat>& images)
{
    auto lock = context_.lock();

    if (!is_recer_ready() || !is_valid_batch(images)) {
        return std::nullopt;
    }

    fastdeploy::vision::OCRResult ocr_result;
    if (!invoke_predict("Recognizer::BatchPredict", images.size(), [&] { return recer_->BatchPredict(images, &ocr_result); })) {
        return std::nullopt;
    }
    if (ocr_result.text.size() != images.size() || ocr_result.rec_scores.size() != images.size()) {
        LogError << "Bad ocr result size" << VAR(images.size()) << VAR(ocr_result.text) << VAR(ocr_result.rec_scores);
        return std::nullopt;
    }

    std::vector<MAA_VISION_NS::OCRRecResult> results;
    results.reserve(images.size());
    for (size_t i = 0; i < images.size(); ++i) {
        results.emplace_back(std::move(ocr_result.text[i]), ocr_result.rec_scores[i]);
    }
    return results;
}

bool FastDeployOCRSession::is_ocrer_ready() const
{
    if (!ocrer_ || !ocrer_->Initialized()) {
        LogError << "OCR pipeline is not initialized";
        return false;
    }
    return true;
}

bool FastDeployOCRSession::is_recer_ready() const
{
    if (!recer_ || !recer_->Initialized()) {
        LogError << "OCR recognizer is not initialized";
        return false;
    }
    return true;
}

bool FastDeployOCRSession::has_uniform_batch_det_shape(const std::vector<cv::Mat>& images) const
{
    const auto shape = batch_det_shape(images.front().size());
    if (!shape) {
        return false;
    }
    return std::ranges::all_of(images, [&](const cv::Mat& image) { return batch_det_shape(image.size()) == shape; });
}

bool FastDeployOCRSession::is_valid_image(const cv::Mat& image)
{
    // FastDeploy expects BGR bytes. A cropped ROI can have padding between rows.
    if (image.empty() || image.dims != 2 || image.type() != CV_8UC3 || image.step[0] < static_cast<size_t>(image.cols) * image.elemSize()) {
        LogError << "Invalid OCR image" << VAR(image.rows) << VAR(image.cols) << VAR(image.type()) << VAR(image.step[0]);
        return false;
    }
    return true;
}

bool FastDeployOCRSession::is_valid_batch(const std::vector<cv::Mat>& images)
{
    if (images.empty()) {
        LogError << "Empty OCR batch";
        return false;
    }
    return std::ranges::all_of(images, &FastDeployOCRSession::is_valid_image);
}

template <typename InputSize, typename PredictFn>
bool FastDeployOCRSession::invoke_predict(const char* operation, const InputSize& input_size, PredictFn&& predict)
{
    bool success = false;
    try {
        success = predict();
    }
    catch (const Ort::Exception& e) {
        const int error_code = e.GetOrtErrorCode();
        LogError << operation << "failed" << VAR(input_size) << VAR(error_code) << VAR(e.what());
        return false;
    }
    if (!success) {
        LogWarn << operation << "returned false" << VAR(input_size);
    }
    return success;
}

MAA_RES_NS_END
