#include "GenericBackendTest.h"

#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "Backend/BackendPlugin.h"
#include "Backend/BackendTensorCheck.h"
#include "MaaFramework/MaaAPI.h"
#include "Resource/BackendInferenceSession.h"
#include "Vision/NeuralNetworkClassifier.h"
#include "Vision/NeuralNetworkDetector.h"

namespace
{

class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, const std::filesystem::path& value)
        : name_(name)
    {
#ifdef _WIN32
        char* old_buf = nullptr;
        size_t old_len = 0;
        if (_dupenv_s(&old_buf, &old_len, name_) == 0 && old_buf) {
            had_old_ = true;
            old_value_ = old_buf;
            free(old_buf);
        }
#else
        if (const char* old = std::getenv(name_)) {
            had_old_ = true;
            old_value_ = old;
        }
#endif
        set(value.string().c_str());
    }

    ~ScopedEnvVar()
    {
        if (had_old_) {
            set(old_value_.c_str());
        }
        else {
            unset();
        }
    }

private:
    void set(const char* v)
    {
#ifdef _WIN32
        _putenv_s(name_, v ? v : "");
#else
        setenv(name_, v ? v : "", 1);
#endif
    }

    void unset()
    {
#ifdef _WIN32
        _putenv_s(name_, "");
#else
        unsetenv(name_);
#endif
    }

    const char* name_ = nullptr;
    bool had_old_ = false;
    std::string old_value_;
};

bool copy_file_binary(const std::filesystem::path& src, const std::filesystem::path& dst)
{
    std::error_code ec;
    return std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
}

bool set_external_provider(MaaResource* res, const char* backend_id, MaaInferenceDevice dev)
{
    if (!MaaResourceSetOption(res, MaaResOption_InferenceBackend, const_cast<char*>(backend_id), std::strlen(backend_id))) {
        return false;
    }
    MaaInferenceExecutionProvider ep = MaaInferenceExecutionProvider_External;
    if (!MaaResourceSetOption(res, MaaResOption_InferenceExecutionProvider, &ep, sizeof(ep))) {
        return false;
    }
    return MaaResourceSetOption(res, MaaResOption_InferenceDevice, &dev, sizeof(dev));
}

// Pure logic, no plugin needed. Every branch here decides whether a real inference result is accepted, so a
// permanently-false product check looks identical to "the backend is broken" instead of "the validator is broken":
// the { 1, 3, 32, 32 } case below is the classifier input that a valid-shape reject once threw away.
bool check_tensor_validation()
{
    size_t count = 0;
    const std::vector<int64_t> nchw { 1, 3, 32, 32 };
    if (!MAA_RES_NS::backend_dims_product(nchw.data(), nchw.size(), count) || count != 3072) {
        std::cerr << "Tensor validation rejected a valid NCHW shape\n";
        return false;
    }

    const std::vector<int64_t> wide(MAA_BACKEND_MAX_OUTPUT_RANK + 1, 2);
    if (MAA_RES_NS::backend_dims_product(wide.data(), wide.size(), count) || MAA_RES_NS::backend_rank_valid(wide.size())) {
        std::cerr << "Tensor validation accepted a rank past the ABI shape array\n";
        return false;
    }

    const std::vector<int64_t> zeroed { 1, 0, 32 };
    const std::vector<int64_t> negated { 1, -1, 32 };
    if (MAA_RES_NS::backend_dims_product(zeroed.data(), zeroed.size(), count)
        || MAA_RES_NS::backend_dims_product(negated.data(), negated.size(), count)) {
        std::cerr << "Tensor validation accepted a non-positive dimension\n";
        return false;
    }

    const std::vector<int64_t> overflowing { INT64_MAX, INT64_MAX };
    if (MAA_RES_NS::backend_dims_product(overflowing.data(), overflowing.size(), count)) {
        std::cerr << "Tensor validation accepted an overflowing product\n";
        return false;
    }

    std::vector<float> pixels(4, 1.0F);
    MaaBackendOutputBuffer buf { };
    buf.data = pixels.data();
    buf.rank = 2;
    buf.shape[0] = 1;
    buf.shape[1] = 4;
    buf.element_count = 4;
    if (!MAA_RES_NS::backend_output_consistent(buf, count) || count != 4) {
        std::cerr << "Tensor validation rejected a self-consistent output\n";
        return false;
    }

    buf.element_count = 2;
    if (MAA_RES_NS::backend_output_consistent(buf, count)) {
        std::cerr << "Tensor validation accepted an output shorter than its own shape\n";
        return false;
    }

    buf.element_count = 4;
    buf.shape[1] = INT32_MAX;
    if (MAA_RES_NS::backend_output_consistent(buf, count)) {
        std::cerr << "Tensor validation accepted a shape beyond the element cap\n";
        return false;
    }

    return true;
}

} // namespace

bool test_generic_backend(
    const std::filesystem::path& exe_dir,
    const std::filesystem::path& testset_dir,
    const std::filesystem::path& work_dir)
{
    if (!check_tensor_validation()) {
        return false;
    }

    std::filesystem::path mock_root = exe_dir / "mock_extensions";
    if (!std::filesystem::exists(mock_root / "mock_backend" / "manifest.json")) {
        mock_root = testset_dir / "mock_extensions";
    }
    if (!std::filesystem::exists(mock_root / "mock_backend" / "manifest.json")) {
        std::cerr << "Mock generic backend extension not found under exe_dir or testset_dir\n";
        return false;
    }

    ScopedEnvVar env_guard("MAA_BACKEND_DIR", mock_root);

    auto backend = MAA_RES_NS::BackendPlugin::get_or_load("mock_backend");
    if (!backend || !backend->ready()) {
        std::cerr << "Failed to load mock_backend plugin\n";
        return false;
    }
    const auto devices = backend->devices();
    if (devices.size() != 2 || devices[0] != "NPU" || devices[1] != "CPU") {
        std::cerr << "Unexpected mock_backend device list\n";
        return false;
    }

    const auto model_dir = testset_dir / "NeuralNetworkCache";
    auto cls = MAA_RES_NS::BackendInferenceSession::create(backend, model_dir / "classifier.onnx", "NPU");
    if (!cls || cls->exec_device() != "NPU [Mock]") {
        std::cerr << "Mock classifier session failed\n";
        return false;
    }
    const cv::Mat white(32, 32, CV_8UC3, cv::Scalar(255, 255, 255));
    MAA_VISION_NS::NeuralNetworkClassifierParam cls_param;
    cls_param.labels = { "white", "black" };
    cls_param.expected = { 0 };
    MAA_VISION_NS::NeuralNetworkClassifier cls_run(white, { cv::Rect(0, 0, 32, 32) }, cls_param, cls, "mock-cls");
    if (!cls_run.best_result() || cls_run.best_result()->cls_index != 0) {
        std::cerr << "Mock classifier inference failed\n";
        return false;
    }

    // Verify metadata introspection + the two fallback scopes + the device circuit breaker.
    std::filesystem::create_directories(work_dir);

    // This case has to run first: the device-level case below leaves NPU marked unavailable for the process, which
    // is exactly the difference being asserted here.
    const auto model_bad_det = work_dir / "detector_model_bad.onnx";
    if (!copy_file_binary(model_dir / "detector.onnx", model_bad_det)) {
        std::cerr << "Failed to stage detector_model_bad fixture\n";
        return false;
    }
    auto model_bad = MAA_RES_NS::BackendInferenceSession::create(backend, model_bad_det, "NPU");
    if (!model_bad || model_bad->exec_device() != "CPU [Mock]" || backend->device_unavailable("NPU")) {
        std::cerr << "A model the device cannot compile must fall back for that model only, not disable the device\n";
        return false;
    }

    const auto fail_npu_det = work_dir / "detector_fail_npu.onnx";
    if (!copy_file_binary(model_dir / "detector.onnx", fail_npu_det)) {
        std::cerr << "Failed to stage detector_fail_npu fixture\n";
        return false;
    }
    auto det = MAA_RES_NS::BackendInferenceSession::create(backend, fail_npu_det, "NPU");
    if (!det || det->exec_device() != "CPU [Mock]" || !backend->device_unavailable("NPU")) {
        std::cerr << "Mock detector NPU->CPU fallback check failed\n";
        return false;
    }
    if (auto it = det->metadata().find("names"); it == det->metadata().end() || it->second.find("cat") == std::string::npos) {
        std::cerr << "Mock detector metadata extraction failed\n";
        return false;
    }
    MAA_VISION_NS::NeuralNetworkDetectorParam det_param;
    det_param.expected = { std::string("dog") };
    det_param.thresholds = { 0.5 };
    MAA_VISION_NS::NeuralNetworkDetector det_run(white, { cv::Rect(0, 0, 32, 32) }, det_param, det, "mock-det");
    if (!det_run.best_result() || det_run.best_result()->label != "dog" || det_run.best_result()->box != cv::Rect(20, 20, 8, 8)) {
        std::cerr << "Mock detector fallback inference failed\n";
        return false;
    }

    // Verify C API Resource option validation, fallback for missing backend, and engine lock on active External backend.
    auto res_missing = MaaResourceCreate();
    if (!set_external_provider(res_missing, "missing_backend", MaaInferenceDevice_Auto)) {
        std::cerr << "Expected missing_backend option accept before load\n";
        MaaResourceDestroy(res_missing);
        return false;
    }
    auto rid = MaaResourcePostBundle(res_missing, (testset_dir / "PipelineSmoking" / "resource").string().c_str());
    MaaResourceWait(res_missing, rid);
    MaaInferenceExecutionProvider cpu_ep = MaaInferenceExecutionProvider_CPU;
    if (!MaaResourceSetOption(res_missing, MaaResOption_InferenceExecutionProvider, &cpu_ep, sizeof(cpu_ep))) {
        std::cerr << "Expected CPU fallback after missing external backend to allow ORT switching\n";
        MaaResourceDestroy(res_missing);
        return false;
    }
    MaaResourceDestroy(res_missing);

    auto res_mock = MaaResourceCreate();
    if (MaaResourceSetOption(res_mock, MaaResOption_InferenceBackend, const_cast<char*>("../bad"), 6)) {
        std::cerr << "Expected invalid backend id rejection\n";
        MaaResourceDestroy(res_mock);
        return false;
    }
    if (!set_external_provider(res_mock, "mock_backend", MaaInferenceDevice_CPU)) {
        std::cerr << "Failed to configure mock_backend on MaaResource\n";
        MaaResourceDestroy(res_mock);
        return false;
    }
    auto mock_rid = MaaResourcePostBundle(res_mock, (testset_dir / "PipelineSmoking" / "resource").string().c_str());
    MaaResourceWait(res_mock, mock_rid);
    if (MaaResourceSetOption(res_mock, MaaResOption_InferenceExecutionProvider, &cpu_ep, sizeof(cpu_ep))) {
        std::cerr << "Expected External engine lock after post_bundle\n";
        MaaResourceDestroy(res_mock);
        return false;
    }
    if (MaaResourceSetOption(res_mock, MaaResOption_InferenceBackend, const_cast<char*>("other"), 5)) {
        std::cerr << "Expected External backend id switch refusal after post_bundle\n";
        MaaResourceDestroy(res_mock);
        return false;
    }
    if (!MaaResourceClear(res_mock) || !MaaResourceSetOption(res_mock, MaaResOption_InferenceExecutionProvider, &cpu_ep, sizeof(cpu_ep))) {
        std::cerr << "Expected switch unlock after MaaResourceClear\n";
        MaaResourceDestroy(res_mock);
        return false;
    }
    MaaResourceDestroy(res_mock);

    std::cout << "Generic external backend ABI & C API tests passed\n";
    return true;
}
