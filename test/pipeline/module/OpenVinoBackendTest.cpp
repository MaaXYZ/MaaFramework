#include "OpenVinoBackendTest.h"

#include <cstring>
#include <fstream>
#include <iostream>
#include <vector>

#include "Backend/BackendPlugin.h"
#include "MaaFramework/MaaAPI.h"
#include "MaaUtils/ImageIo.h"
#include "Resource/BackendInferenceSession.h"
#include "Vision/NeuralNetworkClassifier.h"
#include "Vision/NeuralNetworkDetector.h"

namespace
{

MaaBool ov_test_connected(void*)
{
    return true;
}

MaaBool ov_test_request_uuid(void*, MaaStringBuffer* buffer)
{
    return MaaStringBufferSet(buffer, "openvino-ocr-test");
}

MaaControllerFeature ov_test_get_features(void*)
{
    return MaaControllerFeature_None;
}

MaaBool ov_test_screencap(void* trans_arg, MaaImageBuffer* buffer)
{
    const auto& image = *static_cast<const cv::Mat*>(trans_arg);
    return MaaImageBufferSetRawData(buffer, image.data, image.cols, image.rows, image.type());
}

void append_varint(std::vector<uint8_t>& out, size_t value)
{
    while (true) {
        uint8_t byte = static_cast<uint8_t>(value & 0x7Fu);
        value >>= 7;
        if (value > 0) {
            out.push_back(static_cast<uint8_t>(byte | 0x80u));
        }
        else {
            out.push_back(byte);
            return;
        }
    }
}

void append_length_delimited(std::vector<uint8_t>& out, uint32_t field_number, std::string_view payload)
{
    append_varint(out, (static_cast<size_t>(field_number) << 3) | 2u);
    append_varint(out, payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
}

bool create_detector_with_metadata(const std::filesystem::path& src, const std::filesystem::path& dst)
{
    std::ifstream ifs(src, std::ios::binary);
    if (!ifs.is_open()) {
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());

    std::vector<uint8_t> entry;
    append_length_delimited(entry, 1, "names");
    append_length_delimited(entry, 2, "{0: 'cat', 1: 'dog'}");
    append_length_delimited(bytes, 14, std::string_view(reinterpret_cast<const char*>(entry.data()), entry.size()));

    std::ofstream ofs(dst, std::ios::binary);
    if (!ofs.is_open()) {
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return ofs.good();
}

bool test_sessions(
    const std::shared_ptr<MAA_RES_NS::BackendPlugin>& backend,
    const std::filesystem::path& testset_dir,
    const std::filesystem::path& work_dir,
    const std::string& device)
{
    const auto model_dir = testset_dir / "NeuralNetworkCache";
    auto cls_session = MAA_RES_NS::BackendInferenceSession::create(backend, model_dir / "classifier.onnx", device);
    if (!cls_session || cls_session->input_shape() != std::vector<int64_t> { 1, 3, 32, 32 }) {
        std::cerr << "Backend classifier session failed on " << device << "\n";
        return false;
    }

    const cv::Mat white(32, 32, CV_8UC3, cv::Scalar(255, 255, 255));
    const cv::Mat black(32, 32, CV_8UC3, cv::Scalar(0, 0, 0));
    MAA_VISION_NS::NeuralNetworkClassifierParam cls_param;
    cls_param.labels = { "white", "black" };
    cls_param.expected = { 0 };
    MAA_VISION_NS::NeuralNetworkClassifier white_res(white, { cv::Rect(0, 0, 32, 32) }, cls_param, cls_session, "ov-cls-white");
    if (!white_res.best_result() || white_res.best_result()->cls_index != 0) {
        std::cerr << "Backend classifier white check failed on " << device << "\n";
        return false;
    }
    cls_param.expected = { 1 };
    MAA_VISION_NS::NeuralNetworkClassifier black_res(black, { cv::Rect(0, 0, 32, 32) }, cls_param, cls_session, "ov-cls-black");
    if (!black_res.best_result() || black_res.best_result()->cls_index != 1) {
        std::cerr << "Backend classifier black check failed on " << device << "\n";
        return false;
    }

    std::filesystem::create_directories(work_dir);
    const auto meta_detector_path = work_dir / "detector_with_meta.onnx";
    if (!create_detector_with_metadata(model_dir / "detector.onnx", meta_detector_path)) {
        std::cerr << "Failed to write detector metadata fixture\n";
        return false;
    }

    auto det_session = MAA_RES_NS::BackendInferenceSession::create(backend, meta_detector_path, device);
    if (!det_session || det_session->input_shape() != std::vector<int64_t> { 1, 3, 32, 32 }) {
        std::cerr << "Backend detector session failed on " << device << "\n";
        return false;
    }
    if (auto it = det_session->metadata().find("names");
        it == det_session->metadata().end() || it->second.find("cat") == std::string::npos) {
        std::cerr << "Backend detector metadata extraction failed on " << device << "\n";
        return false;
    }

    MAA_VISION_NS::NeuralNetworkDetectorParam det_param;
    det_param.expected = { std::string("cat") };
    det_param.thresholds = { 0.5 };
    MAA_VISION_NS::NeuralNetworkDetector det_cat(white, { cv::Rect(0, 0, 32, 32) }, det_param, det_session, "ov-det-cat");
    if (!det_cat.best_result() || det_cat.best_result()->label != "cat" || det_cat.best_result()->box != cv::Rect(4, 4, 8, 8)) {
        std::cerr << "Backend detector 'cat' inference check failed on " << device << "\n";
        return false;
    }

    det_param.expected = { std::string("dog") };
    MAA_VISION_NS::NeuralNetworkDetector det_dog(white, { cv::Rect(0, 0, 32, 32) }, det_param, det_session, "ov-det-dog");
    if (!det_dog.best_result() || det_dog.best_result()->label != "dog" || det_dog.best_result()->box != cv::Rect(20, 20, 8, 8)) {
        std::cerr << "Backend detector 'dog' inference check failed on " << device << "\n";
        return false;
    }

    std::cout << "OpenVINO BackendInferenceSession (" << device << ", exec=" << cls_session->exec_device() << ") passed\n";
    return true;
}

bool test_resource_pipeline_ocr(const std::filesystem::path& testset_dir, MaaInferenceDevice device_opt, const char* label)
{
    const auto case_dir = testset_dir / "OCRRegression";
    auto image = MAA_NS::imread(case_dir / "images" / "1448-hbr-2026-08.png");
    if (image.empty()) {
        std::cerr << "Failed to read OCRRegression screenshot for OpenVINO test\n";
        return false;
    }

    static MaaCustomControllerCallbacks callbacks {
        .connect = ov_test_connected,
        .connected = ov_test_connected,
        .request_uuid = ov_test_request_uuid,
        .get_features = ov_test_get_features,
        .screencap = ov_test_screencap,
        .inactive = ov_test_connected,
    };
    auto controller = MaaCustomControllerCreate(&callbacks, &image);
    auto resource = MaaResourceCreate();
    auto cleanup = [&]() {
        MaaResourceDestroy(resource);
        MaaControllerDestroy(controller);
    };

    bool use_raw_size = true;
    if (!MaaControllerSetOption(controller, MaaCtrlOption_ScreenshotUseRawSize, &use_raw_size, sizeof(use_raw_size))) {
        std::cerr << "Failed to enable raw screenshot size on custom controller\n";
        cleanup();
        return false;
    }

    const char backend_id[] = "openvino";
    if (!MaaResourceSetOption(resource, MaaResOption_InferenceBackend, const_cast<char*>(backend_id), sizeof(backend_id) - 1)) {
        std::cerr << "Failed to set OpenVINO backend id\n";
        cleanup();
        return false;
    }

    MaaInferenceExecutionProvider ep = MaaInferenceExecutionProvider_External;
    if (!MaaResourceSetOption(resource, MaaResOption_InferenceExecutionProvider, &ep, sizeof(ep))) {
        std::cerr << "Failed to set External execution provider\n";
        cleanup();
        return false;
    }
    if (!MaaResourceSetOption(resource, MaaResOption_InferenceDevice, &device_opt, sizeof(device_opt))) {
        std::cerr << "Failed to set OpenVINO inference device\n";
        cleanup();
        return false;
    }

    auto ctrl_id = MaaControllerPostConnection(controller);
    auto res_id = MaaResourcePostBundle(resource, (case_dir / "resource").string().c_str());
    MaaControllerWait(controller, ctrl_id);
    MaaResourceWait(resource, res_id);

    // Switching back to CPU while resources are loaded must be rejected until clear().
    MaaInferenceExecutionProvider cpu_ep = MaaInferenceExecutionProvider_CPU;
    if (MaaResourceSetOption(resource, MaaResOption_InferenceExecutionProvider, &cpu_ep, sizeof(cpu_ep))) {
        std::cerr << "Expected engine switch refusal after post_bundle\n";
        cleanup();
        return false;
    }

    auto tasker = MaaTaskerCreate();
    MaaTaskerBindResource(tasker, resource);
    MaaTaskerBindController(tasker, controller);

    constexpr const char* kSoloPipeline = R"json({
        "OvOcrSolo": {
            "recognition": "OCR",
            "roi": [1102, 186, 178, 150],
            "expected": ["\u6218\u6597"],
            "threshold": 0.9,
            "action": "DoNothing"
        }
    })json";
    constexpr const char* kBatchPipeline = R"json({
        "OvOcrBatchEntry": {
            "recognition": "DirectHit",
            "next": ["OvOcrPeer1", "OvOcrPeer2", "OvOcrTarget"]
        },
        "OvOcrPeer1": {
            "recognition": "OCR",
            "roi": [900, 186, 178, 150],
            "expected": ["(?!)"],
            "action": "DoNothing"
        },
        "OvOcrPeer2": {
            "recognition": "OCR",
            "roi": [700, 186, 178, 150],
            "expected": ["(?!)"],
            "action": "DoNothing"
        },
        "OvOcrTarget": {
            "recognition": "OCR",
            "roi": [1102, 186, 178, 150],
            "expected": ["\u6218\u6597"],
            "threshold": 0.9,
            "action": "DoNothing"
        }
    })json";

    bool ok = MaaTaskerInited(tasker);
    if (ok) {
        auto solo_id = MaaTaskerPostTask(tasker, "OvOcrSolo", kSoloPipeline);
        ok = (MaaTaskerWait(tasker, solo_id) == MaaStatus_Succeeded);
    }
    if (ok) {
        auto batch_id = MaaTaskerPostTask(tasker, "OvOcrBatchEntry", kBatchPipeline);
        ok = (MaaTaskerWait(tasker, batch_id) == MaaStatus_Succeeded);
    }

    MaaTaskerDestroy(tasker);

    if (ok) {
        ok = MaaResourceClear(resource) && MaaResourceSetOption(resource, MaaResOption_InferenceExecutionProvider, &cpu_ep, sizeof(cpu_ep));
    }

    cleanup();

    if (!ok) {
        std::cerr << "OpenVINO Pipeline OCR test failed (" << label << ")\n";
        return false;
    }
    std::cout << "OpenVINO Resource + Pipeline OCR (" << label << ") passed\n";
    return true;
}

} // namespace

bool test_openvino_backend(const std::filesystem::path& testset_dir, const std::filesystem::path& work_dir)
{
    auto backend = MAA_RES_NS::BackendPlugin::get_or_load("openvino");
    if (!backend || !backend->ready()) {
        std::cout << "SKIP OpenVINO backend test: extensions/openvino not installed\n";
        return true;
    }

    const auto devices = backend->devices();
    std::cout << "OpenVINO extension loaded, devices count=" << devices.size() << "\n";

    if (!test_sessions(backend, testset_dir, work_dir, "CPU")) {
        return false;
    }

    if (std::ranges::find(devices, "NPU") != devices.end() && backend->probe("NPU")) {
        if (!test_sessions(backend, testset_dir, work_dir, "NPU")) {
            return false;
        }
    }
    else {
        std::cout << "OpenVINO NPU probe unavailable; skipping direct NPU session test\n";
    }

    if (!test_resource_pipeline_ocr(testset_dir, MaaInferenceDevice_CPU, "CPU")) {
        return false;
    }
    if (!test_resource_pipeline_ocr(testset_dir, MaaInferenceDevice_Auto, "Auto")) {
        return false;
    }

    return true;
}
