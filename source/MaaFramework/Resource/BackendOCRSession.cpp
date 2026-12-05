#include "BackendOCRSession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <numeric>
#include <sstream>

#include "Backend/BackendTensorCheck.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "MaaUtils/Platform.h"

MAA_RES_NS_BEGIN

namespace
{

constexpr int kDetMaxSideLen = 960;
constexpr std::array<float, 3> kDetMean = { 0.485f * 255.f, 0.456f * 255.f, 0.406f * 255.f };
constexpr std::array<float, 3> kDetNorm = { 1.f / (0.229f * 255.f), 1.f / (0.224f * 255.f), 1.f / (0.225f * 255.f) };

constexpr int kRecImgH = 48;
constexpr int kRecImgW = 320;
constexpr std::array<float, 3> kRecMean = { 127.5f, 127.5f, 127.5f };
constexpr std::array<float, 3> kRecNorm = { 1.f / 127.5f, 1.f / 127.5f, 1.f / 127.5f };
constexpr double kRecPadValue = 127.0;
constexpr size_t kRecBatchSize = 6;

constexpr std::array<std::pair<int, int>, 3> kStaticDetBuckets = { {
    { 320, 192 },
    { 640, 384 },
    { 960, 544 },
} };
constexpr std::array<int, 3> kStaticRecWidths = { 320, 640, 960 };
constexpr int kRecChunkOverlap = 32;

cv::Mat to_bgr(const cv::Mat& image)
{
    cv::Mat bgr;
    if (image.channels() == 4) {
        cv::cvtColor(image, bgr, cv::COLOR_BGRA2BGR);
    }
    else if (image.channels() == 1) {
        cv::cvtColor(image, bgr, cv::COLOR_GRAY2BGR);
    }
    else {
        bgr = image;
    }
    if (!bgr.isContinuous()) {
        bgr = bgr.clone();
    }
    return bgr;
}

void append_nchw_normalized(const cv::Mat& bgr, const std::array<float, 3>& mean, const std::array<float, 3>& norm, std::vector<float>& dst)
{
    const int h = bgr.rows;
    const int w = bgr.cols;
    const size_t plane = static_cast<size_t>(h) * static_cast<size_t>(w);
    const size_t base = dst.size();
    dst.resize(base + plane * 3);

    float* c0 = dst.data() + base;
    float* c1 = c0 + plane;
    float* c2 = c1 + plane;

    for (int y = 0; y < h; ++y) {
        const uint8_t* row = bgr.ptr<uint8_t>(y);
        const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = 0; x < w; ++x) {
            const size_t idx = row_off + static_cast<size_t>(x);
            c0[idx] = (static_cast<float>(row[x * 3 + 0]) - mean[0]) * norm[0];
            c1[idx] = (static_cast<float>(row[x * 3 + 1]) - mean[1]) * norm[1];
            c2[idx] = (static_cast<float>(row[x * 3 + 2]) - mean[2]) * norm[2];
        }
    }
}

void sort_boxes(std::vector<std::array<int, 8>>& boxes)
{
    std::sort(boxes.begin(), boxes.end(), [](const auto& a, const auto& b) {
        if (a[1] != b[1]) {
            return a[1] < b[1];
        }
        return a[0] < b[0];
    });

    // PaddleOCR's line grouping: within a line (|dy| < 10) a box that starts further left must come first, so bubble
    // it left until it is ordered. The comparison and the swap have to be the same pair of neighbours; swapping
    // boxes[i] against boxes[i + 1] while testing boxes[j] / boxes[j + 1] leaves the reading order wrong whenever
    // j != i, and det_and_rec then returns the text in that wrong order.
    for (size_t i = 1; i < boxes.size(); ++i) {
        size_t j = i;
        while (j > 0 && std::abs(boxes[j][1] - boxes[j - 1][1]) < 10 && boxes[j][0] < boxes[j - 1][0]) {
            std::swap(boxes[j], boxes[j - 1]);
            --j;
        }
    }
}

cv::Mat get_rotate_crop_image(const cv::Mat& src, const std::array<int, 8>& box)
{
    const int x_collect[4] = { box[0], box[2], box[4], box[6] };
    const int y_collect[4] = { box[1], box[3], box[5], box[7] };
    const int left = std::clamp(*std::min_element(x_collect, x_collect + 4), 0, src.cols);
    const int right = std::clamp(*std::max_element(x_collect, x_collect + 4), 0, src.cols);
    const int top = std::clamp(*std::min_element(y_collect, y_collect + 4), 0, src.rows);
    const int bottom = std::clamp(*std::max_element(y_collect, y_collect + 4), 0, src.rows);
    if (right <= left || bottom <= top) {
        return { };
    }

    cv::Mat img_crop = src(cv::Rect(left, top, right - left, bottom - top));
    std::array<std::array<int, 2>, 4> points { };
    for (int i = 0; i < 4; ++i) {
        points[i] = { box[2 * i] - left, box[2 * i + 1] - top };
    }

    const int crop_width = static_cast<int>(std::sqrt(std::pow(points[0][0] - points[1][0], 2) + std::pow(points[0][1] - points[1][1], 2)));
    const int crop_height =
        static_cast<int>(std::sqrt(std::pow(points[0][0] - points[3][0], 2) + std::pow(points[0][1] - points[3][1], 2)));
    if (crop_width <= 0 || crop_height <= 0) {
        return { };
    }

    const cv::Point2f pts_std[4] = {
        cv::Point2f(0.f, 0.f),
        cv::Point2f(static_cast<float>(crop_width), 0.f),
        cv::Point2f(static_cast<float>(crop_width), static_cast<float>(crop_height)),
        cv::Point2f(0.f, static_cast<float>(crop_height)),
    };
    cv::Point2f points_f[4] { };
    for (int i = 0; i < 4; ++i) {
        points_f[i] = cv::Point2f(static_cast<float>(points[i][0]), static_cast<float>(points[i][1]));
    }

    const cv::Mat m = cv::getPerspectiveTransform(points_f, pts_std);
    cv::Mat dst;
    cv::warpPerspective(img_crop, dst, m, cv::Size(crop_width, crop_height), cv::INTER_LINEAR);

    if (static_cast<float>(dst.rows) >= static_cast<float>(dst.cols) * 1.5f) {
        cv::Mat transposed;
        cv::transpose(dst, transposed);
        cv::flip(transposed, transposed, 0);
        return transposed;
    }
    return dst;
}

std::optional<MAA_VISION_NS::OCRRecResult>
    decode_ctc_row(const float* logits, int steps, int num_classes, const std::vector<std::string>& labels)
{
    std::string text;
    float score = 0.f;
    int count = 0;
    int last_index = 0;
    for (int n = 0; n < steps; ++n) {
        const float* row = logits + static_cast<size_t>(n) * static_cast<size_t>(num_classes);
        const float* max_it = std::max_element(row, row + num_classes);
        const int argmax_idx = static_cast<int>(max_it - row);
        const float max_val = *max_it;
        if (argmax_idx > 0 && !(n > 0 && argmax_idx == last_index)) {
            score += max_val;
            count += 1;
            if (argmax_idx >= static_cast<int>(labels.size())) {
                LogError << "OCR CTC index out of range" << VAR(argmax_idx) << VAR(labels.size());
                return std::nullopt;
            }
            text += labels[argmax_idx];
        }
        last_index = argmax_idx;
    }
    score /= (static_cast<float>(count) + 1e-6f);
    if (count == 0 || std::isnan(score)) {
        score = 0.f;
    }
    return MAA_VISION_NS::OCRRecResult { std::move(text), score };
}

// One CTC step of the PP-OCR recognizer covers roughly this many horizontal pixels, which is what turns the
// 32-pixel chunk overlap into a bound in characters.
constexpr size_t kRecPixelsPerChar = 8;

// Merge a chunked static-rec window into the text collected so far.
//
// Adjacent windows deliberately share kRecChunkOverlap pixels so a glyph is never cut in half, which also means the
// characters inside that strip are recognized twice. Appending each decoded window wholesale duplicates them, so
// strip the longest tail of the collected text that the new window repeats. The repeat can only cover the overlap
// strip, and the bound keeps a genuine repeated character ("00", "LL") at the seam from being eaten.
void append_chunk_text(std::string& merged, const std::string& chunk)
{
    if (chunk.empty()) {
        return;
    }

    constexpr size_t kMaxOverlapChars = kRecChunkOverlap / kRecPixelsPerChar + 1;
    // UTF-8 characters are at most 4 bytes, and a cut inside a sequence would splice bytes from two different
    // characters together.
    const size_t limit = std::min(kMaxOverlapChars * 4, std::min(merged.size(), chunk.size()));
    for (size_t k = limit; k > 0; --k) {
        if (k < chunk.size() && (static_cast<unsigned char>(chunk[k]) & 0xC0) == 0x80) {
            continue;
        }
        if (merged.compare(merged.size() - k, k, chunk, 0, k) == 0) {
            merged.append(chunk, k, std::string::npos);
            return;
        }
    }
    merged += chunk;
}

} // namespace

std::shared_ptr<BackendOCRSession>
    BackendOCRSession::create(std::shared_ptr<BackendPlugin> backend, const std::filesystem::path& dir, std::string device_id)
{
    if (!backend || !backend->ready()) {
        LogError << "BackendPlugin is not ready for OCR" << VAR(dir);
        return nullptr;
    }

    auto session = std::shared_ptr<BackendOCRSession>(new BackendOCRSession(std::move(backend), dir, std::move(device_id)));
    if (!session->load()) {
        return nullptr;
    }
    return session;
}

BackendOCRSession::BackendOCRSession(std::shared_ptr<BackendPlugin> backend, std::filesystem::path dir, std::string device_id)
    : backend_(std::move(backend))
    , dir_(std::move(dir))
    , device_id_(std::move(device_id))
    , use_static_buckets_(device_id_.starts_with("NPU"))
{
}

BackendOCRSession::~BackendOCRSession()
{
    std::lock_guard lock(mutex_);
    release_sessions(false);
    if (backend_ && backend_->ready() && backend_->api().output_free) {
        backend_->api().output_free(&output_buf_);
    }
}

void BackendOCRSession::release_sessions(bool abandon)
{
    if (!backend_ || !backend_->ready() || !backend_->api().session_release) {
        return;
    }
    const auto& api = backend_->api();
    const int32_t abandon_flag = abandon ? 1 : 0;
    if (det_dynamic_ != 0) {
        api.session_release(det_dynamic_, abandon_flag);
        det_dynamic_ = 0;
    }
    if (rec_dynamic_ != 0) {
        api.session_release(rec_dynamic_, abandon_flag);
        rec_dynamic_ = 0;
    }
    for (auto& [_, handle] : det_buckets_) {
        if (handle != 0) {
            api.session_release(handle, abandon_flag);
        }
    }
    det_buckets_.clear();
    for (auto& [_, handle] : rec_buckets_) {
        if (handle != 0) {
            api.session_release(handle, abandon_flag);
        }
    }
    rec_buckets_.clear();
}

bool BackendOCRSession::load_keys(const std::filesystem::path& path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        LogError << "Failed to open OCR keys" << VAR(path);
        return false;
    }
    std::stringstream content;
    content << ifs.rdbuf();

    labels_.clear();
    labels_.emplace_back("#");
    std::string line;
    while (std::getline(content, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        labels_.emplace_back(std::move(line));
    }
    labels_.emplace_back(" ");
    return true;
}

bool BackendOCRSession::switch_to_cpu_locked(std::string_view reason, MaaBackendStatus failure_status)
{
    if (device_id_ == "CPU") {
        return false;
    }
    const auto devices = backend_->devices();
    if (std::ranges::find(devices, "CPU") == devices.end()) {
        return false;
    }

    // The device breaker is process-wide, so only a failure that says something about the device may trip it: a
    // status that describes the device, or an inference the backend actually started and lost. A model this device
    // cannot compile moves this session to CPU and leaves the accelerator to everyone else.
    const bool device_failed =
        BackendPlugin::is_device_health_failure(failure_status) || failure_status == MAA_BACKEND_ERR_INFER_FAILED;
    if (device_failed) {
        backend_->mark_device_unavailable(device_id_, reason);
    }

    // Releasing a session can block inside the runtime, so on a static-shape device (or one that just failed) ask
    // the backend to abandon it instead of waiting on hardware that may be wedged.
    release_sessions(use_static_buckets_ || device_failed);
    device_id_ = "CPU";
    use_static_buckets_ = false;
    LogWarn << "OCR session falling back to backend CPU" << VAR(dir_) << VAR(reason) << VAR(static_cast<int>(failure_status));
    return true;
}

MaaBackendSessionHandle BackendOCRSession::compile_ocr_session(
    const std::filesystem::path& model_path,
    const std::array<int64_t, 4>& shape,
    std::string& out_device,
    MaaBackendStatus& out_status) const
{
    const auto& api = backend_->api();
    const std::string model_utf8 = MAA_NS::path_to_utf8_string(model_path);

    MaaBackendSessionHandle handle = 0;
    std::array<char, 128> exec_buf { };
    std::array<char, 512> err_buf { };
    const MaaBackendStatus st = api.session_create(
        model_utf8.c_str(),
        device_id_.c_str(),
        "ocr",
        shape.data(),
        shape.size(),
        &handle,
        exec_buf.data(),
        exec_buf.size(),
        err_buf.data(),
        err_buf.size());
    out_status = st;
    if (st != MAA_BACKEND_OK || handle == 0) {
        LogWarn << "Failed to compile OCR session" << VAR(model_path) << VAR(device_id_) << VAR(static_cast<int>(st)) << VAR(err_buf.data());
        return 0;
    }

    out_device = exec_buf.data();
    return handle;
}

MaaBackendSessionHandle
    BackendOCRSession::get_or_create_det_session(const BucketSize* static_bucket, std::string& out_device, MaaBackendStatus* out_status)
{
    if (out_status) {
        *out_status = MAA_BACKEND_OK;
    }
    if (static_bucket != nullptr) {
        if (auto it = det_buckets_.find(*static_bucket); it != det_buckets_.end()) {
            return it->second;
        }
    }
    else if (det_dynamic_ != 0) {
        return det_dynamic_;
    }

    const std::array<int64_t, 4> shape = static_bucket != nullptr
                                             ? std::array<int64_t, 4> { 1, 3, static_bucket->height, static_bucket->width }
                                             : std::array<int64_t, 4> { 1, 3, 0, 0 };
    MaaBackendStatus status = MAA_BACKEND_OK;
    MaaBackendSessionHandle handle = compile_ocr_session(det_path_, shape, out_device, status);
    if (out_status) {
        *out_status = status;
    }
    if (handle == 0) {
        return 0;
    }

    if (static_bucket != nullptr) {
        det_buckets_.emplace(*static_bucket, handle);
    }
    else {
        det_dynamic_ = handle;
    }
    return handle;
}

MaaBackendSessionHandle
    BackendOCRSession::get_or_create_rec_session(int static_width, std::string& out_device, MaaBackendStatus* out_status)
{
    if (out_status) {
        *out_status = MAA_BACKEND_OK;
    }
    if (static_width > 0) {
        if (auto it = rec_buckets_.find(static_width); it != rec_buckets_.end()) {
            return it->second;
        }
    }
    else if (rec_dynamic_ != 0) {
        return rec_dynamic_;
    }

    // A batch of 0 asks the backend for a dynamic batch dimension. Only a backend that advertises dynamic_batch may
    // be asked for one; the others compile a fixed single-crop recognizer and the host infers one crop per call
    // (see rec_batch_dynamic_locked).
    const bool dynamic_batch = (backend_->manifest().capabilities & MAA_BACKEND_CAP_DYNAMIC_BATCH) != 0;
    const std::array<int64_t, 4> shape = static_width > 0
                                             ? std::array<int64_t, 4> { 1, 3, kRecImgH, static_width }
                                             : std::array<int64_t, 4> { dynamic_batch ? 0 : 1, 3, kRecImgH, 0 };
    MaaBackendStatus status = MAA_BACKEND_OK;
    MaaBackendSessionHandle handle = compile_ocr_session(rec_path_, shape, out_device, status);
    if (out_status) {
        *out_status = status;
    }
    if (handle == 0) {
        return 0;
    }

    if (static_width > 0) {
        rec_buckets_.emplace(static_width, handle);
    }
    else {
        rec_dynamic_ = handle;
    }
    return handle;
}

bool BackendOCRSession::load()
{
    const auto keys_path = dir_ / "keys.txt";
    rec_path_ = dir_ / "rec.onnx";
    det_path_ = dir_ / "det.onnx";

    std::error_code ec;
    if (!std::filesystem::exists(rec_path_, ec) || !std::filesystem::exists(keys_path, ec)) {
        LogError << "Missing rec.onnx or keys.txt in OCR dir" << VAR(dir_);
        return false;
    }
    if (!load_keys(keys_path)) {
        return false;
    }

    has_det_ = std::filesystem::exists(det_path_, ec);

    std::lock_guard lock(mutex_);
    std::string exec_rec;
    MaaBackendStatus rec_status = MAA_BACKEND_OK;
    MaaBackendSessionHandle rec_handle = get_or_create_rec_session(use_static_buckets_ ? kStaticRecWidths.front() : 0, exec_rec, &rec_status);
    // The CPU fallback is a device question, not a static-bucket question: a GPU or any other accelerator that
    // cannot compile the model still has to reach the backend's CPU device.
    if (rec_handle == 0 && switch_to_cpu_locked("OCR rec compile failed", rec_status)) {
        rec_handle = get_or_create_rec_session(0, exec_rec, &rec_status);
    }
    if (rec_handle == 0) {
        return false;
    }

    std::string exec_det;
    if (has_det_) {
        MaaBackendStatus det_status = MAA_BACKEND_OK;
        const BucketSize default_bucket { kStaticDetBuckets.back().first, kStaticDetBuckets.back().second };
        MaaBackendSessionHandle det_handle =
            get_or_create_det_session(use_static_buckets_ ? &default_bucket : nullptr, exec_det, &det_status);
        if (det_handle == 0 && switch_to_cpu_locked("OCR det compile failed", det_status)) {
            if (get_or_create_rec_session(0, exec_rec, &rec_status) == 0) {
                return false;
            }
            det_handle = get_or_create_det_session(nullptr, exec_det, &det_status);
        }
        if (det_handle == 0) {
            return false;
        }
    }

    LogInfo << "Loaded backend OCR session" << VAR(dir_) << VAR(device_id_) << VAR(exec_rec) << VAR(exec_det) << VAR(labels_.size());
    return true;
}

std::optional<std::vector<std::array<int, 8>>> BackendOCRSession::detect_locked(const cv::Mat& bgr)
{
    if (!has_det_) {
        LogError << "OCR det model not present";
        return std::nullopt;
    }

    const int ori_w = bgr.cols;
    const int ori_h = bgr.rows;
    float ratio = 1.f;
    if (std::max(ori_w, ori_h) > kDetMaxSideLen) {
        ratio = ori_h > ori_w ? static_cast<float>(kDetMaxSideLen) / static_cast<float>(ori_h)
                              : static_cast<float>(kDetMaxSideLen) / static_cast<float>(ori_w);
    }
    int resize_h = static_cast<int>(static_cast<float>(ori_h) * ratio);
    int resize_w = static_cast<int>(static_cast<float>(ori_w) * ratio);
    resize_h = std::max(static_cast<int>(std::round(static_cast<float>(resize_h) / 32.f) * 32), 32);
    resize_w = std::max(static_cast<int>(std::round(static_cast<float>(resize_w) / 32.f) * 32), 32);

    cv::Mat resized;
    if (resize_w == ori_w && resize_h == ori_h) {
        resized = bgr;
    }
    else {
        cv::resize(bgr, resized, cv::Size(resize_w, resize_h), 0, 0, cv::INTER_LINEAR);
    }

    int infer_w = resize_w;
    int infer_h = resize_h;
    MaaBackendSessionHandle handle = 0;
    std::string exec_dev;
    BucketSize chosen_bucket { };
    MaaBackendStatus det_status = MAA_BACKEND_OK;

    if (use_static_buckets_) {
        bool found = false;
        for (const auto& [bw, bh] : kStaticDetBuckets) {
            if (resize_w <= bw && resize_h <= bh) {
                chosen_bucket = BucketSize { bw, bh };
                found = true;
                break;
            }
        }
        if (!found) {
            const float fit = std::min(
                static_cast<float>(kStaticDetBuckets.back().first) / static_cast<float>(resize_w),
                static_cast<float>(kStaticDetBuckets.back().second) / static_cast<float>(resize_h));
            resize_w = std::max(static_cast<int>(std::floor(static_cast<float>(resize_w) * fit / 32.f) * 32), 32);
            resize_h = std::max(static_cast<int>(std::floor(static_cast<float>(resize_h) * fit / 32.f) * 32), 32);
            cv::resize(bgr, resized, cv::Size(resize_w, resize_h), 0, 0, cv::INTER_LINEAR);
            chosen_bucket = BucketSize { kStaticDetBuckets.back().first, kStaticDetBuckets.back().second };
        }
        infer_w = chosen_bucket.width;
        infer_h = chosen_bucket.height;
        cv::Mat canvas = cv::Mat::zeros(infer_h, infer_w, CV_8UC3);
        resized.copyTo(canvas(cv::Rect(0, 0, resize_w, resize_h)));
        resized = std::move(canvas);
        handle = get_or_create_det_session(&chosen_bucket, exec_dev, &det_status);
    }
    else {
        handle = get_or_create_det_session(nullptr, exec_dev, &det_status);
    }

    if (handle == 0) {
        // A compile failure on a static-bucket device is often a device problem, but it can also be this model on
        // this device, so switch_to_cpu_locked decides whether the whole device is marked. The retry runs the
        // dynamic branch, because the CPU fallback clears use_static_buckets_, so recursion ends after one level.
        if (switch_to_cpu_locked("OCR det compile failed", det_status)) {
            return detect_locked(bgr);
        }
        return std::nullopt;
    }

    std::vector<float> input;
    append_nchw_normalized(resized, kDetMean, kDetNorm, input);
    const std::array<int64_t, 4> shape { 1, 3, infer_h, infer_w };
    const MaaBackendTensorView view {
        .data = input.data(),
        .element_count = input.size(),
        .shape = shape.data(),
        .rank = shape.size(),
    };

    std::array<char, 512> err_buf { };
    const MaaBackendStatus st = backend_->api().session_infer(handle, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
    if (st != MAA_BACKEND_OK) {
        LogWarn << "Backend OCR det infer failed" << VAR(device_id_) << VAR(static_cast<int>(st)) << VAR(err_buf.data());
        // Not limited to use_static_buckets_: any accelerator that loses an inference has to reach the CPU device.
        if (switch_to_cpu_locked(err_buf.data(), st)) {
            return detect_locked(bgr);
        }
        return std::nullopt;
    }

    const size_t expected_elems = static_cast<size_t>(infer_h) * static_cast<size_t>(infer_w);
    size_t out_count = 0;
    if (!backend_output_consistent(output_buf_, out_count) || !output_buf_.data || out_count < expected_elems) {
        LogError << "Unexpected OCR det output" << VAR(output_buf_.rank) << VAR(output_buf_.element_count)
                 << VAR(output_buf_.capacity) << VAR(expected_elems);
        return std::nullopt;
    }

    cv::Mat full_pred(infer_h, infer_w, CV_32F, output_buf_.data);
    cv::Mat pred_crop = (resize_w == infer_w && resize_h == infer_h) ? full_pred : full_pred(cv::Rect(0, 0, resize_w, resize_h)).clone();

    fastdeploy::FDTensor pred_tensor;
    pred_tensor.SetData({ 1, 1, resize_h, resize_w }, fastdeploy::FDDataType::FP32, pred_crop.data);

    std::vector<std::vector<std::array<int, 8>>> batch_boxes;
    const std::vector<std::array<int, 4>> img_info { { ori_w, ori_h, resize_w, resize_h } };
    if (!det_postprocessor_.Run({ pred_tensor }, &batch_boxes, img_info) || batch_boxes.empty()) {
        return std::vector<std::array<int, 8>> { };
    }
    return std::move(batch_boxes.front());
}

std::optional<MAA_VISION_NS::OCRRecResult> BackendOCRSession::rec_single_static(const cv::Mat& bgr, MaaBackendStatus* out_status)
{
    if (out_status) {
        *out_status = MAA_BACKEND_OK;
    }

    const float ratio = static_cast<float>(bgr.cols) / static_cast<float>(bgr.rows);
    const int target_w = std::max(static_cast<int>(std::ceil(static_cast<float>(kRecImgH) * ratio)), 1);

    int bucket_w = kStaticRecWidths.back();
    for (int cand : kStaticRecWidths) {
        if (target_w <= cand) {
            bucket_w = cand;
            break;
        }
    }

    cv::Mat resized;
    cv::resize(bgr, resized, cv::Size(target_w, kRecImgH), 0, 0, cv::INTER_LINEAR);

    std::string merged_text;
    float score_sum = 0.f;
    int chunks = 0;

    const int stride = std::max(bucket_w - kRecChunkOverlap, 1);
    for (int start = 0; start < target_w; start += stride) {
        const int slice_w = std::min(bucket_w, target_w - start);
        cv::Mat slice = resized(cv::Rect(start, 0, slice_w, kRecImgH));
        cv::Mat padded;
        if (slice_w < bucket_w) {
            cv::copyMakeBorder(
                slice,
                padded,
                0,
                0,
                0,
                bucket_w - slice_w,
                cv::BORDER_CONSTANT,
                cv::Scalar(kRecPadValue, kRecPadValue, kRecPadValue));
        }
        else {
            padded = slice.isContinuous() ? slice : slice.clone();
        }

        std::string exec_dev;
        MaaBackendStatus rec_status = MAA_BACKEND_OK;
        MaaBackendSessionHandle handle = get_or_create_rec_session(bucket_w, exec_dev, &rec_status);
        if (handle == 0) {
            if (out_status) {
                *out_status = rec_status;
            }
            return std::nullopt;
        }

        std::vector<float> input;
        append_nchw_normalized(padded, kRecMean, kRecNorm, input);
        const std::array<int64_t, 4> shape { 1, 3, kRecImgH, bucket_w };
        const MaaBackendTensorView view {
            .data = input.data(),
            .element_count = input.size(),
            .shape = shape.data(),
            .rank = shape.size(),
        };
        std::array<char, 512> err_buf { };
        const MaaBackendStatus st =
            backend_->api().session_infer(handle, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
        if (st != MAA_BACKEND_OK) {
            LogWarn << "Backend static OCR rec infer failed" << VAR(device_id_) << VAR(static_cast<int>(st)) << VAR(err_buf.data());
            if (out_status) {
                *out_status = st;
            }
            return std::nullopt;
        }

        // steps and classes come from the backend, so they are bounded against the element count before decode_ctc_row
        // walks shape[rank-2] * shape[rank-1] floats. A result that does not describe itself is the plugin's problem,
        // not the device's, so it reports not_supported: the session still moves to CPU, but the process-wide breaker
        // is left alone.
        size_t out_count = 0;
        if (!backend_output_consistent(output_buf_, out_count) || output_buf_.rank < 2 || !output_buf_.data) {
            LogError << "Unexpected backend static OCR rec output" << VAR(output_buf_.rank) << VAR(output_buf_.element_count)
                     << VAR(output_buf_.capacity);
            if (out_status) {
                *out_status = MAA_BACKEND_ERR_NOT_SUPPORTED;
            }
            return std::nullopt;
        }
        const int steps = static_cast<int>(output_buf_.shape[output_buf_.rank - 2]);
        const int classes = static_cast<int>(output_buf_.shape[output_buf_.rank - 1]);
        if (steps <= 0 || classes <= 0 || static_cast<size_t>(steps) * static_cast<size_t>(classes) > out_count) {
            LogError << "Backend static OCR rec output is too small for its own shape" << VAR(steps) << VAR(classes) << VAR(out_count);
            if (out_status) {
                *out_status = MAA_BACKEND_ERR_NOT_SUPPORTED;
            }
            return std::nullopt;
        }
        auto res = decode_ctc_row(output_buf_.data, steps, classes, labels_);
        if (!res) {
            if (out_status) {
                *out_status = MAA_BACKEND_ERR_NOT_SUPPORTED;
            }
            return std::nullopt;
        }
        append_chunk_text(merged_text, res->first);
        score_sum += res->second;
        ++chunks;

        if (start + slice_w >= target_w) {
            break;
        }
    }

    return MAA_VISION_NS::OCRRecResult { std::move(merged_text), chunks > 0 ? score_sum / static_cast<float>(chunks) : 0.f };
}

std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> BackendOCRSession::rec_batch_locked(const std::vector<const cv::Mat*>& images)
{
    if (images.empty()) {
        return std::vector<MAA_VISION_NS::OCRRecResult> { };
    }

    if (use_static_buckets_) {
        std::vector<MAA_VISION_NS::OCRRecResult> results;
        results.reserve(images.size());
        for (const cv::Mat* image : images) {
            if (!image || image->empty()) {
                return std::nullopt;
            }
            MaaBackendStatus rec_status = MAA_BACKEND_OK;
            auto res = rec_single_static(to_bgr(*image), &rec_status);
            if (!res) {
                if (switch_to_cpu_locked("OCR rec infer failed", rec_status)) {
                    return rec_batch_dynamic_locked(images);
                }
                return std::nullopt;
            }
            results.emplace_back(std::move(*res));
        }
        return results;
    }

    return rec_batch_dynamic_locked(images);
}

std::optional<std::vector<MAA_VISION_NS::OCRRecResult>>
    BackendOCRSession::rec_batch_dynamic_locked(const std::vector<const cv::Mat*>& images)
{
    float max_wh_ratio = static_cast<float>(kRecImgW) / static_cast<float>(kRecImgH);
    for (const cv::Mat* image : images) {
        if (!image || image->empty()) {
            LogError << "Empty OCR rec image";
            return std::nullopt;
        }
        max_wh_ratio = std::max(max_wh_ratio, static_cast<float>(image->cols) / static_cast<float>(image->rows));
    }
    const int img_w = std::max(static_cast<int>(kRecImgH * max_wh_ratio), 1);

    std::vector<float> input;
    input.reserve(images.size() * 3 * static_cast<size_t>(kRecImgH) * static_cast<size_t>(img_w));

    for (const cv::Mat* image : images) {
        const cv::Mat bgr = to_bgr(*image);
        const float ratio = static_cast<float>(bgr.cols) / static_cast<float>(bgr.rows);
        const int resize_w = std::min(static_cast<int>(std::ceil(static_cast<float>(kRecImgH) * ratio)), img_w);

        cv::Mat resized;
        if (resize_w == bgr.cols && kRecImgH == bgr.rows) {
            resized = bgr;
        }
        else {
            cv::resize(bgr, resized, cv::Size(std::max(resize_w, 1), kRecImgH), 0, 0, cv::INTER_LINEAR);
        }
        if (img_w > resized.cols) {
            cv::copyMakeBorder(
                resized,
                resized,
                0,
                0,
                0,
                img_w - resized.cols,
                cv::BORDER_CONSTANT,
                cv::Scalar(kRecPadValue, kRecPadValue, kRecPadValue));
        }
        if (!resized.isContinuous()) {
            resized = resized.clone();
        }
        append_nchw_normalized(resized, kRecMean, kRecNorm, input);
    }

    std::string exec_dev;
    MaaBackendStatus rec_status = MAA_BACKEND_OK;
    MaaBackendSessionHandle handle = get_or_create_rec_session(0, exec_dev, &rec_status);
    if (handle == 0) {
        if (switch_to_cpu_locked("OCR rec compile failed", rec_status)) {
            return rec_batch_dynamic_locked(images);
        }
        return std::nullopt;
    }

    // A backend without dynamic_batch was handed a recognizer compiled for a single crop, so it cannot take the whole
    // batch. Feed it one crop per inference; every crop is already padded to img_w, so the shape stays fixed and the
    // pre-built tensor is simply sliced.
    const bool dynamic_batch = (backend_->manifest().capabilities & MAA_BACKEND_CAP_DYNAMIC_BATCH) != 0;
    const size_t per_call = dynamic_batch ? images.size() : 1;
    const size_t crop_elems = 3 * static_cast<size_t>(kRecImgH) * static_cast<size_t>(img_w);

    // The slices below are taken out of the pre-built tensor, so the stride has to be exactly one crop per image.
    if (input.size() != images.size() * crop_elems) {
        LogError << "OCR rec tensor is not one crop per image" << VAR(input.size()) << VAR(images.size()) << VAR(crop_elems);
        return std::nullopt;
    }

    std::vector<MAA_VISION_NS::OCRRecResult> results;
    results.reserve(images.size());

    for (size_t start = 0; start < images.size(); start += per_call) {
        const size_t count = std::min(per_call, images.size() - start);
        const std::array<int64_t, 4> shape { static_cast<int64_t>(count), 3, kRecImgH, img_w };
        const MaaBackendTensorView view {
            .data = input.data() + start * crop_elems,
            .element_count = count * crop_elems,
            .shape = shape.data(),
            .rank = shape.size(),
        };
        std::array<char, 512> err_buf { };
        const MaaBackendStatus st =
            backend_->api().session_infer(handle, &view, &output_buf_, 0, err_buf.data(), err_buf.size());
        if (st != MAA_BACKEND_OK) {
            LogWarn << "Backend OCR rec infer failed" << VAR(device_id_) << VAR(static_cast<int>(st)) << VAR(err_buf.data());
            if (switch_to_cpu_locked(err_buf.data(), st)) {
                return rec_batch_dynamic_locked(images);
            }
            return std::nullopt;
        }

        // Everything below is a shape the backend chose, so it bounds the CTC walk instead of trusting it. An output
        // that does not describe itself is the plugin's problem and not the device's: report not_supported so the
        // session moves to CPU without tripping the process-wide breaker.
        size_t out_count = 0;
        if (!backend_output_consistent(output_buf_, out_count) || output_buf_.rank < 3 || !output_buf_.data) {
            LogError << "Unexpected backend OCR rec output" << VAR(output_buf_.rank) << VAR(output_buf_.element_count)
                     << VAR(output_buf_.capacity);
            if (switch_to_cpu_locked("OCR rec returned an inconsistent output", MAA_BACKEND_ERR_NOT_SUPPORTED)) {
                return rec_batch_dynamic_locked(images);
            }
            return std::nullopt;
        }

        const size_t batch = static_cast<size_t>(output_buf_.shape[0]);
        const int steps = static_cast<int>(output_buf_.shape[1]);
        const int classes = static_cast<int>(output_buf_.shape[2]);
        const size_t row_stride = static_cast<size_t>(steps) * static_cast<size_t>(classes);
        // Dividing instead of multiplying: batch and row_stride both come from the backend.
        if (batch != count || steps <= 0 || classes <= 0 || row_stride > out_count / std::max<size_t>(batch, 1)) {
            LogError << "Unexpected backend OCR rec shape" << VAR(batch) << VAR(count) << VAR(steps) << VAR(classes)
                     << VAR(out_count);
            if (switch_to_cpu_locked("OCR rec returned an inconsistent shape", MAA_BACKEND_ERR_NOT_SUPPORTED)) {
                return rec_batch_dynamic_locked(images);
            }
            return std::nullopt;
        }

        for (size_t b = 0; b < batch; ++b) {
            auto res = decode_ctc_row(output_buf_.data + b * row_stride, steps, classes, labels_);
            if (!res) {
                return std::nullopt;
            }
            results.emplace_back(std::move(*res));
        }
    }
    return results;
}

std::optional<MAA_VISION_NS::OCRDetRecResult> BackendOCRSession::det_and_rec(const cv::Mat& image_in)
{
    std::lock_guard lock(mutex_);
    if (image_in.empty()) {
        LogError << "OCR input image is empty";
        return std::nullopt;
    }

    const cv::Mat bgr = to_bgr(image_in);

    std::vector<std::array<int, 8>> boxes;
    if (has_det_) {
        auto boxes_opt = detect_locked(bgr);
        if (!boxes_opt) {
            return std::nullopt;
        }
        boxes = std::move(*boxes_opt);
        sort_boxes(boxes);
    }
    else {
        // rec.onnx + keys.txt without det.onnx is a supported resource (OCRResMgr::load_session treats det as
        // optional), so a combined call recognizes the whole frame instead of failing on a detector that was never
        // there. The box is reported back so debug draws and hit-testing stay consistent with the crop used.
        const int right = std::max(bgr.cols - 1, 0);
        const int bottom = std::max(bgr.rows - 1, 0);
        boxes.emplace_back(std::array<int, 8> { 0, 0, right, 0, right, bottom, 0, bottom });
    }

    std::vector<cv::Mat> image_list;
    std::vector<std::array<int, 8>> valid_boxes;
    if (boxes.empty()) {
        image_list.emplace_back(bgr);
    }
    else {
        image_list.reserve(boxes.size());
        valid_boxes.reserve(boxes.size());
        for (const auto& box : boxes) {
            cv::Mat crop = get_rotate_crop_image(bgr, box);
            if (!crop.empty()) {
                image_list.emplace_back(std::move(crop));
                valid_boxes.emplace_back(box);
            }
        }
        if (image_list.empty()) {
            return MAA_VISION_NS::OCRDetRecResult { };
        }
    }

    std::vector<float> width_list;
    width_list.reserve(image_list.size());
    for (const auto& img : image_list) {
        width_list.push_back(static_cast<float>(img.cols) / static_cast<float>(img.rows));
    }

    std::vector<int> indices(image_list.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](int a, int b) { return width_list[a] < width_list[b]; });

    MAA_VISION_NS::OCRDetRecResult result;
    result.texts.resize(image_list.size());
    result.scores.resize(image_list.size());

    for (size_t start = 0; start < image_list.size(); start += kRecBatchSize) {
        const size_t end = std::min(start + kRecBatchSize, image_list.size());
        std::vector<const cv::Mat*> batch;
        batch.reserve(end - start);
        for (size_t i = start; i < end; ++i) {
            batch.emplace_back(&image_list[indices[i]]);
        }
        auto batch_res = rec_batch_locked(batch);
        if (!batch_res || batch_res->size() != batch.size()) {
            return std::nullopt;
        }
        for (size_t i = start; i < end; ++i) {
            auto& [text, score] = (*batch_res)[i - start];
            result.texts[indices[i]] = std::move(text);
            result.scores[indices[i]] = score;
        }
    }

    result.boxes = boxes.empty() ? std::move(boxes) : std::move(valid_boxes);
    return result;
}

std::optional<MAA_VISION_NS::OCRRecResult> BackendOCRSession::rec(const cv::Mat& image)
{
    std::lock_guard lock(mutex_);
    auto res = rec_batch_locked({ &image });
    if (!res || res->empty()) {
        return std::nullopt;
    }
    return std::move(res->front());
}

std::optional<std::vector<MAA_VISION_NS::OCRRecResult>> BackendOCRSession::batch_rec(const std::vector<cv::Mat>& images)
{
    std::lock_guard lock(mutex_);
    std::vector<const cv::Mat*> batch;
    batch.reserve(images.size());
    for (const auto& image : images) {
        batch.emplace_back(&image);
    }
    return rec_batch_locked(batch);
}

MAA_RES_NS_END
