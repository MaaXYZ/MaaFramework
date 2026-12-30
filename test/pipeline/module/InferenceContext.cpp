#include "InferenceContext.h"

#include <algorithm>
#include <chrono>
#include <functional>
#include <future>
#include <iostream>
#include <numeric>

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"
#endif

#include "Resource/FastDeployOCRSession.h"
#include "Resource/InferenceContext.h"
#include "Resource/InferenceResMgr.h"
#include "Resource/OrtSession.h"

MAA_SUPPRESS_CV_WARNINGS_BEGIN
#include "fastdeploy/vision/ocr/ppocr/ppocr_v4.h"
#include "fastdeploy/vision/ocr/ppocr/recognizer.h"
MAA_SUPPRESS_CV_WARNINGS_END

namespace
{
using namespace std::chrono_literals;

bool blocks_while_locked(const std::function<bool()>& operation)
{
    auto lock = MAA_RES_NS::InferenceContext(true).lock();
    std::promise<void> started;
    auto result = std::async(std::launch::async, [&] {
        started.set_value();
        return operation();
    });
    started.get_future().wait();
    const bool blocked = result.wait_for(50ms) == std::future_status::timeout;
    lock.unlock();
    return result.get() && blocked;
}

bool completes_while_locked(const std::function<bool()>& operation)
{
    auto lock = MAA_RES_NS::InferenceContext(true).lock();
    auto result = std::async(std::launch::async, operation);
    const bool completed = result.wait_for(5s) == std::future_status::ready;
    lock.unlock();
    return result.get() && completed;
}

bool test_ort_context(const std::filesystem::path& testset_dir)
{
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "inference-context-test");
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(1);
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeDefault);
    const auto model = testset_dir / "NeuralNetworkCache" / "classifier.onnx";

    // CPU models exercise the synchronization boundaries without requiring a GPU.
    MAA_RES_NS::InferenceContext context(true);
    std::shared_ptr<MAA_RES_NS::OrtSession> session;
    if (!blocks_while_locked([&] {
            session = MAA_RES_NS::OrtSession::create(env, model, options, memory, context);
            return session != nullptr;
        })) {
        std::cerr << "GPU session creation did not wait for the shared lock\n";
        return false;
    }

    // Reconfiguring a resource must not change an existing session's policy.
    context = {};
    const auto& shape = session->input_shape();
    const auto size = std::accumulate(shape.begin(), shape.end(), int64_t { 1 }, std::multiplies<int64_t> {});
    const std::vector<float> input(size, 1.0f);
    if (!blocks_while_locked([&] { return session->run(input).has_value(); })) {
        std::cerr << "GPU inference did not retain its original context\n";
        return false;
    }

    if (!completes_while_locked([&] {
            auto cpu = MAA_RES_NS::OrtSession::create(env, model, options, memory);
            return cpu && cpu->run(input).has_value();
        })) {
        std::cerr << "CPU session lifecycle was blocked by GPU operations\n";
        return false;
    }

    auto last_reference = session;
    if (!completes_while_locked([&] {
            session.reset();
            return true;
        })) {
        std::cerr << "Releasing a non-final model reference was blocked\n";
        return false;
    }

    if (!blocks_while_locked([&] {
            last_reference.reset();
            return true;
        })) {
        std::cerr << "GPU session destruction did not retain its original context\n";
        return false;
    }

    // Resource cleanup can release the last model reference while already locked.
    auto lock = MAA_RES_NS::InferenceContext(true).lock();
    context = MAA_RES_NS::InferenceContext(true);
    session = MAA_RES_NS::OrtSession::create(env, model, options, memory, context);
    if (!session) {
        return false;
    }
    session.reset();
    if (MAA_RES_NS::OrtSession::create(env, model / "missing.onnx", options, memory, context)) {
        std::cerr << "Loading a missing model unexpectedly succeeded\n";
        return false;
    }
    return true;
}

// Only the advertised device changes; these methods never invoke a GPU runtime.
class StubRecognizer final : public fastdeploy::vision::ocr::Recognizer
{
public:
    explicit StubRecognizer(fastdeploy::Device device) { runtime_option.device = device; }

    bool Initialized() const override { return ready; }

    bool Predict(const cv::Mat&, std::string* text, float* score) override
    {
        ++calls;
        if (throw_on_predict) {
            throw Ort::Exception("recognizer device removed", ORT_RUNTIME_EXCEPTION);
        }
        *text = "test";
        *score = 1.0f;
        return true;
    }

    bool BatchPredict(const std::vector<cv::Mat>& images, fastdeploy::vision::OCRResult* result) override
    {
        ++calls;
        if (throw_on_predict) {
            throw Ort::Exception("batch recognizer device removed", ORT_RUNTIME_EXCEPTION);
        }
        result->text.assign(images.size(), "test");
        result->rec_scores.assign(images.size(), 1.0f);
        return true;
    }

    bool ready = true;
    bool throw_on_predict = false;
    int calls = 0;
};

class ThrowingPipeline final : public fastdeploy::pipeline::PPOCRv4
{
public:
    using PPOCRv4::PPOCRv4;

    bool Initialized() const override { return ready; }

    bool Predict(const cv::Mat&, fastdeploy::vision::OCRResult*) override
    {
        ++calls;
        throw Ort::Exception("detector device removed", ORT_RUNTIME_EXCEPTION);
    }

    bool BatchPredict(const std::vector<cv::Mat>&, std::vector<fastdeploy::vision::OCRResult>*) override
    {
        ++calls;
        throw Ort::Exception("batch detector device removed", ORT_RUNTIME_EXCEPTION);
    }

    bool ready = true;
    int calls = 0;
};

class FixedShapeSession final : public MAA_RES_NS::FastDeployOCRSession
{
public:
    using FastDeployOCRSession::FastDeployOCRSession;

    // Reach BatchPredict without loading a detector model just to query its input shape.
    std::optional<cv::Size> batch_det_shape(const cv::Size& size) const override { return size; }
};

bool test_ocr_runtime_errors()
{
    auto detector = std::make_shared<fastdeploy::vision::ocr::DBDetector>();
    auto recognizer = std::make_shared<StubRecognizer>(fastdeploy::Device::DIRECTML);
    auto pipeline = std::make_shared<ThrowingPipeline>(detector.get(), recognizer.get());
    FixedShapeSession session(detector, recognizer, pipeline);
    // A valid ROI may retain a larger row stride than its own width.
    const cv::Mat source(36, 48, CV_8UC3, cv::Scalar::all(255));
    const cv::Mat image = source(cv::Rect(1, 2, 32, 32));
    cv::Mat short_row = image;
    short_row.step[0] = image.cols * image.elemSize() - 1;
    const int dims[] = { 2, 32, 32 };
    for (const auto& bad : { cv::Mat(),
                             cv::Mat(0, 32, CV_8UC3),
                             cv::Mat(32, 0, CV_8UC3),
                             cv::Mat(32, 32, CV_8UC1),
                             cv::Mat(32, 32, CV_8UC4),
                             cv::Mat(32, 32, CV_32FC3),
                             cv::Mat(3, dims, CV_8UC3),
                             short_row }) {
        if (session.det_and_rec(bad) || session.rec(bad) || session.batch_det_and_rec({ image, bad })
            || session.batch_rec({ image, bad })) {
            std::cerr << "OCR accepted an invalid image\n";
            return false;
        }
    }
    if (session.batch_rec({}) || session.batch_det_and_rec({})) {
        std::cerr << "OCR accepted an empty batch\n";
        return false;
    }

    pipeline->ready = recognizer->ready = false;
    if (session.det_and_rec(image) || session.rec(image) || session.batch_det_and_rec({ image }) || session.batch_rec({ image })
        || pipeline->calls != 0 || recognizer->calls != 0) {
        std::cerr << "Invalid OCR requests must not reach FastDeploy\n";
        return false;
    }

    pipeline->ready = recognizer->ready = true;
    recognizer->throw_on_predict = true;
    if (session.det_and_rec(image) || session.batch_det_and_rec({ image, image }) || pipeline->calls != 2 || session.rec(image)
        || session.batch_rec({ image, image }) || recognizer->calls != 2) {
        std::cerr << "OCR runtime exceptions must fail the prediction\n";
        return false;
    }

    recognizer->throw_on_predict = false;
    const auto matches_expected = [](const MAA_VISION_NS::OCRRecResult& result) {
        const auto& [text, score] = result;
        return text == "test" && score == 1.0f;
    };
    const auto single = session.rec(image);
    if (!single || !matches_expected(*single)) {
        std::cerr << "Unexpected OCR result after a failed prediction\n";
        return false;
    }

    const auto batch = session.batch_rec({ image, image });
    if (!batch || batch->size() != 2 || !std::ranges::all_of(*batch, matches_expected)) {
        std::cerr << "Unexpected batch OCR results after a failed prediction\n";
        return false;
    }
    return true;
}

bool test_ocr_context()
{
    const cv::Mat image(16, 16, CV_8UC3, cv::Scalar(255, 255, 255));
    for (const auto device :
         { fastdeploy::Device::CUDA, fastdeploy::Device::DIRECTML, fastdeploy::Device::WEBGPU, fastdeploy::Device::COREML }) {
        const MAA_RES_NS::InferenceContext context(true);
        std::shared_ptr<StubRecognizer> model;
        if (!blocks_while_locked([&] {
                model = context.make_shared<StubRecognizer>(device);
                return model != nullptr;
            })) {
            std::cerr << "OCR model creation did not wait for GPU operations\n";
            return false;
        }
        auto session = std::make_shared<MAA_RES_NS::FastDeployOCRSession>(nullptr, model, nullptr);
        // The session captures the device, independent of later option changes.
        model->runtime_option.UseCpu();
        model.reset();

        if (!blocks_while_locked([&] { return session->rec(image).has_value(); })
            || !blocks_while_locked([&] { return session->batch_rec({ image, image }).has_value(); })
            || !blocks_while_locked([&] { return !session->det_and_rec(image).has_value(); }) || !blocks_while_locked([&] {
                   session.reset();
                   return true;
               })) {
            std::cerr << "OCR operations did not retain the shared GPU context for device " << static_cast<int>(device) << '\n';
            return false;
        }
    }

    if (!completes_while_locked([&] {
            const MAA_RES_NS::InferenceContext context;
            auto model = context.make_shared<StubRecognizer>(fastdeploy::Device::CPU);
            MAA_RES_NS::FastDeployOCRSession session(nullptr, std::move(model), nullptr);
            return session.rec(image).has_value() && session.batch_rec({ image }).has_value() && !session.det_and_rec(image).has_value();
        })) {
        std::cerr << "CPU OCR operations were blocked by GPU operations\n";
        return false;
    }
    return true;
}

bool test_provider_context(const std::filesystem::path& testset_dir)
{
    MAA_RES_NS::InferenceResMgr manager;
    bool configured = false;
    // Even a failed GPU configuration must wait for other GPU operations.
    if (!blocks_while_locked([&] {
            configured = manager.use_cuda(0);
            return true;
        })) {
        std::cerr << "GPU provider configuration did not wait for the shared lock\n";
        return false;
    }

    if (configured && !blocks_while_locked([&] { return manager.use_cpu(); })) {
        std::cerr << "Switching away from a GPU provider did not wait for the shared lock\n";
        return false;
    }

    manager.lazy_load_classifier(testset_dir / "NeuralNetworkCache");
    if (!completes_while_locked([&] { return manager.classifier("classifier.onnx") != nullptr; })) {
        std::cerr << "CPU model loading was blocked after a failed or reset GPU provider\n";
        return false;
    }
    return true;
}
}

bool test_inference_context(const std::filesystem::path& testset_dir)
{
    auto unlocked = MAA_RES_NS::InferenceContext().lock();
    if (unlocked.mutex() != nullptr || unlocked.owns_lock()) {
        std::cerr << "Disabled inference synchronization did not return an empty lock\n";
        return false;
    }

    if (!test_ort_context(testset_dir) || !test_ocr_context() || !test_ocr_runtime_errors() || !test_provider_context(testset_dir)) {
        return false;
    }
    std::cout << "GPU inference context: shared lifecycle lock, backend snapshots and CPU bypass passed\n";
    return true;
}
