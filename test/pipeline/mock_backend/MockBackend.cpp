#include "MaaBackendApi/MaaBackendApi.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <numeric>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace
{

enum class MockKind
{
    Classifier,
    Detector,
    Unknown,
};

struct MockSession
{
    MockKind kind = MockKind::Unknown;
    std::string device;
    std::vector<int64_t> input_shape { 1, 3, 32, 32 };
    std::string metadata_json = "{}";
};

struct MockState
{
    std::mutex mutex;
    uint32_t init_count = 0;
    bool npu_disabled = false;
    MaaBackendSessionHandle next_handle = 1;
    std::unordered_map<MaaBackendSessionHandle, MockSession> sessions;
};

MockState& state()
{
    static MockState s_state;
    return s_state;
}

void write_cstr(char* buf, size_t cap, std::string_view text) noexcept
{
    if (!buf || cap == 0) {
        return;
    }
    const size_t n = text.size() < (cap - 1) ? text.size() : (cap - 1);
    if (n > 0) {
        std::memcpy(buf, text.data(), n);
    }
    buf[n] = '\0';
}

bool contains_ci(std::string_view haystack, std::string_view needle) noexcept
{
    return haystack.find(needle) != std::string_view::npos;
}

} // namespace

extern "C"
{
    MAA_BACKEND_API uint32_t maa_backend_abi_version(void)
    {
        return MAA_BACKEND_ABI_VERSION;
    }

    MAA_BACKEND_API const char* maa_backend_id(void)
    {
        return "mock_backend";
    }

    MAA_BACKEND_API MaaBackendCapabilities maa_backend_capabilities(void)
    {
        return MAA_BACKEND_CAP_ONNX | MAA_BACKEND_CAP_OCR_DET | MAA_BACKEND_CAP_OCR_REC | MAA_BACKEND_CAP_DEVICE_INFO
               | MAA_BACKEND_CAP_EXCLUSIVE_LOCK | MAA_BACKEND_CAP_MODEL_INTROSPECTION;
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_init(const char* /*cache_root_utf8*/, const char* /*backend_config_utf8*/, char* /*err_buf*/, size_t /*err_cap*/)
    {
        auto& st = state();
        std::lock_guard lock(st.mutex);
        ++st.init_count;
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API void maa_backend_shutdown(void)
    {
        auto& st = state();
        std::lock_guard lock(st.mutex);
        if (st.init_count > 1) {
            --st.init_count;
            return;
        }
        st.init_count = 0;
        st.sessions.clear();
        st.npu_disabled = false;
        st.next_handle = 1;
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_devices(MaaBackendDeviceList* out_devices, char* err_buf, size_t err_cap)
    {
        if (!out_devices) {
            write_cstr(err_buf, err_cap, "out_devices is null");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        std::memset(out_devices, 0, sizeof(*out_devices));
        write_cstr(out_devices->device_ids[0], MAA_BACKEND_DEVICE_ID_CAP, "NPU");
        write_cstr(out_devices->device_ids[1], MAA_BACKEND_DEVICE_ID_CAP, "CPU");
        out_devices->count = 2;
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_probe(const char* device_id_utf8, const char* /*model_path_utf8*/, char* err_buf, size_t err_cap)
    {
        if (!device_id_utf8 || device_id_utf8[0] == '\0') {
            write_cstr(err_buf, err_cap, "device is empty");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        const std::string_view dev(device_id_utf8);
        if (dev != "CPU" && dev != "NPU") {
            write_cstr(err_buf, err_cap, "unsupported mock device");
            return MAA_BACKEND_ERR_NOT_SUPPORTED;
        }
        auto& st = state();
        std::lock_guard lock(st.mutex);
        if (dev == "NPU" && st.npu_disabled) {
            write_cstr(err_buf, err_cap, "mock NPU unavailable");
            return MAA_BACKEND_ERR_DEVICE_DISABLED;
        }
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_device_info(const char* device_id_utf8, MaaBackendDeviceInfo* out_info, char* err_buf, size_t err_cap)
    {
        if (!device_id_utf8 || !out_info) {
            write_cstr(err_buf, err_cap, "invalid arguments");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        std::memset(out_info, 0, sizeof(*out_info));
        const std::string_view dev(device_id_utf8);
        if (dev == "NPU") {
            write_cstr(out_info->name, MAA_BACKEND_DEVICE_NAME_CAP, "Mock NPU");
            out_info->driver_version = 1'005'000;
            auto& st = state();
            std::lock_guard lock(st.mutex);
            out_info->available = st.npu_disabled ? 0 : 1;
            return MAA_BACKEND_OK;
        }
        if (dev == "CPU") {
            write_cstr(out_info->name, MAA_BACKEND_DEVICE_NAME_CAP, "Mock CPU");
            out_info->available = 1;
            return MAA_BACKEND_OK;
        }
        write_cstr(err_buf, err_cap, "unknown mock device");
        return MAA_BACKEND_ERR_NOT_SUPPORTED;
    }

    MAA_BACKEND_API int32_t maa_backend_device_unavailable(const char* device_id_utf8)
    {
        if (device_id_utf8 && std::string_view(device_id_utf8) == "NPU") {
            auto& st = state();
            std::lock_guard lock(st.mutex);
            return st.npu_disabled ? 1 : 0;
        }
        return 0;
    }

    MAA_BACKEND_API void maa_backend_mark_device_unavailable(const char* device_id_utf8, const char* /*reason_utf8*/)
    {
        if (device_id_utf8 && std::string_view(device_id_utf8) == "NPU") {
            auto& st = state();
            std::lock_guard lock(st.mutex);
            st.npu_disabled = true;
        }
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_lock_acquire(const char* /*device_id_utf8*/, uint32_t /*timeout_ms*/, char* /*err_buf*/, size_t /*err_cap*/)
    {
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API void maa_backend_lock_release(const char* /*device_id_utf8*/)
    {
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_create(
        const char* model_path_utf8,
        const char* device_id_utf8,
        const char* /*cache_subdir_utf8*/,
        const int64_t* input_shape,
        size_t rank,
        MaaBackendSessionHandle* out_handle,
        char* exec_device_buf,
        size_t exec_device_cap,
        char* err_buf,
        size_t err_cap)
    {
        if (!model_path_utf8 || !device_id_utf8 || !out_handle) {
            write_cstr(err_buf, err_cap, "invalid arguments");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        if ((input_shape == nullptr) != (rank == 0)) {
            write_cstr(err_buf, err_cap, "shape and rank mismatch");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        *out_handle = 0;

        const std::string_view model_sv(model_path_utf8);
        const std::string_view dev_sv(device_id_utf8);

        if (dev_sv == "NPU" && contains_ci(model_sv, "detector_fail_npu")) {
            // A device-level fault: the host may mark this device unavailable for the whole process after it.
            write_cstr(err_buf, err_cap, "simulated NPU device init failure");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
        if (dev_sv == "NPU" && contains_ci(model_sv, "detector_model_bad")) {
            // A fault of the model put on the device: the host must fall back for this session only and keep the
            // device for everything else.
            write_cstr(err_buf, err_cap, "simulated model compile failure on NPU");
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }

        MockSession sess;
        sess.device = std::string(dev_sv);
        if (input_shape && rank > 0) {
            sess.input_shape.assign(input_shape, input_shape + rank);
        }
        if (contains_ci(model_sv, "detector")) {
            sess.kind = MockKind::Detector;
            sess.metadata_json = R"({"names":"{0: 'cat', 1: 'dog'}"})";
        }
        else {
            sess.kind = MockKind::Classifier;
        }

        auto& st = state();
        std::lock_guard lock(st.mutex);
        const MaaBackendSessionHandle handle = st.next_handle++;
        st.sessions.emplace(handle, std::move(sess));
        *out_handle = handle;
        write_cstr(exec_device_buf, exec_device_cap, std::string(dev_sv) + " [Mock]");
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_infer(
        MaaBackendSessionHandle handle,
        const MaaBackendTensorView* input,
        MaaBackendOutputBuffer* output,
        int32_t /*caller_holds_lock*/,
        char* err_buf,
        size_t err_cap)
    {
        if (!handle || !input || !input->data || !output) {
            write_cstr(err_buf, err_cap, "invalid infer args");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        MockKind kind = MockKind::Unknown;
        {
            auto& st = state();
            std::lock_guard lock(st.mutex);
            auto it = st.sessions.find(handle);
            if (it == st.sessions.end()) {
                write_cstr(err_buf, err_cap, "invalid handle");
                return MAA_BACKEND_ERR_INVALID_ARG;
            }
            kind = it->second.kind;
        }

        double sum = 0.0;
        for (size_t i = 0; i < input->element_count; ++i) {
            sum += static_cast<double>(input->data[i]);
        }
        const float mean = input->element_count > 0 ? static_cast<float>(sum / static_cast<double>(input->element_count)) : 0.f;

        auto ensure_cap = [&](size_t need) -> bool {
            if (need <= output->capacity) {
                return true;
            }
            float* buf = static_cast<float*>(std::realloc(output->data, need * sizeof(float)));
            if (!buf) {
                return false;
            }
            output->data = buf;
            output->capacity = need;
            return true;
        };

        if (kind == MockKind::Classifier) {
            if (!ensure_cap(2)) {
                write_cstr(err_buf, err_cap, "oom");
                return MAA_BACKEND_ERR_INFER_FAILED;
            }
            output->data[0] = mean;
            output->data[1] = 1.0f - mean;
            output->element_count = 2;
            output->rank = 2;
            output->shape[0] = 1;
            output->shape[1] = 2;
            return MAA_BACKEND_OK;
        }

        if (kind == MockKind::Detector) {
            if (!ensure_cap(12)) {
                write_cstr(err_buf, err_cap, "oom");
                return MAA_BACKEND_ERR_INFER_FAILED;
            }
            const float out[12] {
                8.f, 24.f, 8.f, 24.f, 8.f, 8.f, 8.f, 8.f, 0.9f * mean, 0.1f * mean, 0.1f * mean, 0.8f * mean,
            };
            std::memcpy(output->data, out, sizeof(out));
            output->element_count = 12;
            output->rank = 3;
            output->shape[0] = 1;
            output->shape[1] = 6;
            output->shape[2] = 2;
            return MAA_BACKEND_OK;
        }

        write_cstr(err_buf, err_cap, "unknown mock session kind");
        return MAA_BACKEND_ERR_INFER_FAILED;
    }

    MAA_BACKEND_API void maa_backend_output_free(MaaBackendOutputBuffer* output)
    {
        if (!output) {
            return;
        }
        std::free(output->data);
        std::memset(output, 0, sizeof(*output));
    }

    MAA_BACKEND_API void maa_backend_session_release(MaaBackendSessionHandle handle, int32_t /*abandon_if_exclusive*/)
    {
        auto& st = state();
        std::lock_guard lock(st.mutex);
        st.sessions.erase(handle);
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_input_shape(
        MaaBackendSessionHandle handle,
        int64_t* out_shape,
        size_t* in_out_rank,
        char* err_buf,
        size_t err_cap)
    {
        if (!handle || !in_out_rank) {
            write_cstr(err_buf, err_cap, "invalid shape args");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        auto& st = state();
        std::lock_guard lock(st.mutex);
        auto it = st.sessions.find(handle);
        if (it == st.sessions.end()) {
            write_cstr(err_buf, err_cap, "invalid handle");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        const size_t req = it->second.input_shape.size();
        const size_t cap = *in_out_rank;
        *in_out_rank = req;
        if (!out_shape || cap < req) {
            return MAA_BACKEND_ERR_BUFFER_TOO_SMALL;
        }
        std::memcpy(out_shape, it->second.input_shape.data(), req * sizeof(int64_t));
        return MAA_BACKEND_OK;
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_metadata(
        MaaBackendSessionHandle handle,
        char* out_json_utf8,
        size_t* in_out_size,
        char* err_buf,
        size_t err_cap)
    {
        if (!handle || !in_out_size) {
            write_cstr(err_buf, err_cap, "invalid metadata args");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        auto& st = state();
        std::lock_guard lock(st.mutex);
        auto it = st.sessions.find(handle);
        if (it == st.sessions.end()) {
            write_cstr(err_buf, err_cap, "invalid handle");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }
        const size_t req = it->second.metadata_json.size() + 1;
        const size_t cap = *in_out_size;
        *in_out_size = req;
        if (!out_json_utf8 || cap < req) {
            return MAA_BACKEND_ERR_BUFFER_TOO_SMALL;
        }
        std::memcpy(out_json_utf8, it->second.metadata_json.c_str(), req);
        return MAA_BACKEND_OK;
    }
}
