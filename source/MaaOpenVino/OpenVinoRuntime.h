#pragma once

#include "MaaBackendApi/MaaBackendApi.h"

#include <cstddef>
#include <cstdint>

namespace maa_openvino
{

MaaBackendStatus init_runtime(const char* cache_root_utf8, const char* backend_config_utf8, char* err_buf, size_t err_cap);
void shutdown_runtime();

MaaBackendStatus list_devices(MaaBackendDeviceList* out_devices, char* err_buf, size_t err_cap);
MaaBackendStatus probe_device(const char* device_id_utf8, const char* model_path_utf8, char* err_buf, size_t err_cap);
MaaBackendStatus get_device_info(const char* device_id_utf8, MaaBackendDeviceInfo* out_info, char* err_buf, size_t err_cap);

int32_t is_device_unavailable(const char* device_id_utf8);
void mark_device_unavailable(const char* device_id_utf8, const char* reason_utf8);

MaaBackendStatus acquire_lock(const char* device_id_utf8, uint32_t timeout_ms, char* err_buf, size_t err_cap);
void release_lock(const char* device_id_utf8);

MaaBackendStatus create_session(
    const char* model_path_utf8,
    const char* device_id_utf8,
    const char* cache_subdir_utf8,
    const int64_t* input_shape,
    size_t rank,
    MaaBackendSessionHandle* out_handle,
    char* exec_device_buf,
    size_t exec_device_cap,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus run_infer(
    MaaBackendSessionHandle handle,
    const MaaBackendTensorView* input,
    MaaBackendOutputBuffer* output,
    int32_t caller_holds_lock,
    char* err_buf,
    size_t err_cap);

MaaBackendStatus
    get_session_input_shape(MaaBackendSessionHandle handle, int64_t* out_shape, size_t* in_out_rank, char* err_buf, size_t err_cap);

MaaBackendStatus
    get_session_metadata_json(MaaBackendSessionHandle handle, char* out_json_utf8, size_t* in_out_size, char* err_buf, size_t err_cap);

void free_output_buffer(MaaBackendOutputBuffer* output);
void release_session(MaaBackendSessionHandle handle, int32_t abandon_if_exclusive);

} // namespace maa_openvino
