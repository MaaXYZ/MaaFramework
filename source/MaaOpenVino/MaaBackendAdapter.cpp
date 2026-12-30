#include "MaaBackendApi/MaaBackendApi.h"
#include "OpenVinoRuntime.h"

#include <cstdio>

namespace maa_openvino::adapter
{

constexpr const char* kBackendId = "openvino";
constexpr MaaBackendCapabilities kCapabilities = MAA_BACKEND_CAP_ONNX | MAA_BACKEND_CAP_OCR_DET | MAA_BACKEND_CAP_OCR_REC
                                                 | MAA_BACKEND_CAP_DYNAMIC_BATCH | MAA_BACKEND_CAP_DEVICE_INFO
                                                 | MAA_BACKEND_CAP_EXCLUSIVE_LOCK | MAA_BACKEND_CAP_MODEL_INTROSPECTION;

void write_err(char* buf, size_t cap, const char* msg) noexcept
{
    if (!buf || cap == 0) {
        return;
    }
    std::snprintf(buf, cap, "%s", msg ? msg : "");
}

} // namespace maa_openvino::adapter

extern "C"
{
    MAA_BACKEND_API uint32_t maa_backend_abi_version(void)
    {
        return MAA_BACKEND_ABI_VERSION;
    }

    MAA_BACKEND_API const char* maa_backend_id(void)
    {
        return maa_openvino::adapter::kBackendId;
    }

    MAA_BACKEND_API MaaBackendCapabilities maa_backend_capabilities(void)
    {
        return maa_openvino::adapter::kCapabilities;
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_init(const char* cache_root_utf8, const char* backend_config_utf8, char* err_buf, size_t err_cap)
    {
        try {
            return maa_openvino::init_runtime(cache_root_utf8, backend_config_utf8, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_init");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
    }

    MAA_BACKEND_API void maa_backend_shutdown(void)
    {
        try {
            maa_openvino::shutdown_runtime();
        }
        catch (...) {
            // No exception may cross C ABI boundaries.
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_devices(MaaBackendDeviceList* out_devices, char* err_buf, size_t err_cap)
    {
        try {
            return maa_openvino::list_devices(out_devices, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_devices");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_probe(const char* device_id_utf8, const char* model_path_utf8, char* err_buf, size_t err_cap)
    {
        try {
            return maa_openvino::probe_device(device_id_utf8, model_path_utf8, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_probe");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_device_info(const char* device_id_utf8, MaaBackendDeviceInfo* out_info, char* err_buf, size_t err_cap)
    {
        try {
            return maa_openvino::get_device_info(device_id_utf8, out_info, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_device_info");
            return MAA_BACKEND_ERR_INIT_FAILED;
        }
    }

    MAA_BACKEND_API int32_t maa_backend_device_unavailable(const char* device_id_utf8)
    {
        try {
            return maa_openvino::is_device_unavailable(device_id_utf8);
        }
        catch (...) {
            return 1;
        }
    }

    MAA_BACKEND_API void maa_backend_mark_device_unavailable(const char* device_id_utf8, const char* reason_utf8)
    {
        try {
            maa_openvino::mark_device_unavailable(device_id_utf8, reason_utf8);
        }
        catch (...) {
            // No exception may cross C ABI boundaries.
        }
    }

    MAA_BACKEND_API MaaBackendStatus
        maa_backend_lock_acquire(const char* device_id_utf8, uint32_t timeout_ms, char* err_buf, size_t err_cap)
    {
        try {
            return maa_openvino::acquire_lock(device_id_utf8, timeout_ms, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_lock_acquire");
            return MAA_BACKEND_ERR_LOCK_TIMEOUT;
        }
    }

    MAA_BACKEND_API void maa_backend_lock_release(const char* device_id_utf8)
    {
        try {
            maa_openvino::release_lock(device_id_utf8);
        }
        catch (...) {
            // No exception may cross C ABI boundaries.
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_create(
        const char* model_path_utf8,
        const char* device_id_utf8,
        const char* cache_subdir_utf8,
        const int64_t* input_shape,
        size_t rank,
        MaaBackendSessionHandle* out_handle,
        char* exec_device_buf,
        size_t exec_device_cap,
        char* err_buf,
        size_t err_cap)
    {
        try {
            return maa_openvino::create_session(
                model_path_utf8,
                device_id_utf8,
                cache_subdir_utf8,
                input_shape,
                rank,
                out_handle,
                exec_device_buf,
                exec_device_cap,
                err_buf,
                err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_session_create");
            return MAA_BACKEND_ERR_COMPILE_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_infer(
        MaaBackendSessionHandle handle,
        const MaaBackendTensorView* input,
        MaaBackendOutputBuffer* output,
        int32_t caller_holds_lock,
        char* err_buf,
        size_t err_cap)
    {
        try {
            return maa_openvino::run_infer(handle, input, output, caller_holds_lock, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_session_infer");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_input_shape(
        MaaBackendSessionHandle handle,
        int64_t* out_shape,
        size_t* in_out_rank,
        char* err_buf,
        size_t err_cap)
    {
        try {
            return maa_openvino::get_session_input_shape(handle, out_shape, in_out_rank, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_session_input_shape");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }

    MAA_BACKEND_API MaaBackendStatus maa_backend_session_metadata(
        MaaBackendSessionHandle handle,
        char* out_json_utf8,
        size_t* in_out_size,
        char* err_buf,
        size_t err_cap)
    {
        try {
            return maa_openvino::get_session_metadata_json(handle, out_json_utf8, in_out_size, err_buf, err_cap);
        }
        catch (...) {
            maa_openvino::adapter::write_err(err_buf, err_cap, "unexpected exception in maa_backend_session_metadata");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }
    }

    MAA_BACKEND_API void maa_backend_output_free(MaaBackendOutputBuffer* output)
    {
        try {
            maa_openvino::free_output_buffer(output);
        }
        catch (...) {
            // No exception may cross C ABI boundaries.
        }
    }

    MAA_BACKEND_API void maa_backend_session_release(MaaBackendSessionHandle handle, int32_t abandon_if_exclusive)
    {
        try {
            maa_openvino::release_session(handle, abandon_if_exclusive);
        }
        catch (...) {
            // No exception may cross C ABI boundaries.
        }
    }
}
