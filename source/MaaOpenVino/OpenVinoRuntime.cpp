#include "OpenVinoRuntime.h"

#include <openvino/openvino.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace maa_openvino::detail
{

constexpr uint32_t kDefaultNpuLockTimeoutMs = 30000;
constexpr auto kProbeTimeout = std::chrono::seconds(5);
constexpr size_t kMaxAbandonedNpuModels = 8;

struct CompiledEntry
{
    ov::CompiledModel model;
    ov::InferRequest request;
    std::vector<int64_t> input_shape;
    std::string metadata_json = "{}";
    bool is_npu = false;
    std::mutex infer_mutex;
};

struct LeakedEntry
{
    ov::CompiledModel model;
    ov::InferRequest request;
};

struct RuntimeState
{
    std::mutex init_mutex;
    uint32_t init_ref_count = 0;

    std::mutex core_mutex;
    std::unique_ptr<ov::Core> core;
    std::filesystem::path cache_root;
    std::filesystem::path plugins_xml;

    uint32_t npu_driver_version = 0;
    std::string npu_device_name;
    bool npu_info_queried = false;

    std::timed_mutex npu_mutex;
    std::mutex npu_owner_mutex;
    bool npu_explicit_locked = false;
    std::thread::id npu_lock_owner;
    std::atomic<bool> npu_unavailable { false };

    std::mutex models_mutex;
    MaaBackendSessionHandle next_handle = 1;
    std::unordered_map<MaaBackendSessionHandle, std::shared_ptr<CompiledEntry>> models;

    std::mutex leak_mutex;
    std::vector<LeakedEntry> abandoned;

    std::mutex probe_cache_mutex;
    std::unordered_map<std::string, bool> probe_cache;

    std::mutex probe_threads_mutex;
    std::vector<std::thread> probe_threads;
};

RuntimeState& state()
{
    // Allocate intentionally with non-destroying singleton storage so abandoned NPU handles
    // (when an NPU fault prevented teardown) never run OpenVINO/TBB destructors inside FreeLibrary Loader Lock.
    static auto* s_state = new RuntimeState();
    return *s_state;
}

void write_cstr(char* buf, size_t cap, std::string_view text) noexcept
{
    if (!buf || cap == 0) {
        return;
    }
    const size_t copy_len = std::min(text.size(), cap - 1);
    if (copy_len > 0) {
        std::memcpy(buf, text.data(), copy_len);
    }
    buf[copy_len] = '\0';
}

bool device_is_npu(std::string_view device) noexcept
{
    return device.starts_with("NPU");
}

bool device_is_cpu(std::string_view device) noexcept
{
    return device == "CPU";
}

std::filesystem::path path_from_utf8(const char* utf8)
{
    if (!utf8 || utf8[0] == '\0') {
        return { };
    }
#ifdef _WIN32
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8)));
#else
    return std::filesystem::path(utf8);
#endif
}

std::string utf8_from_path(const std::filesystem::path& path)
{
#ifdef _WIN32
    const auto u8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
#else
    return path.string();
#endif
}

bool is_safe_cache_subdir(const char* subdir_utf8)
{
    if (!subdir_utf8 || subdir_utf8[0] == '\0') {
        return true;
    }
    const std::string_view raw(subdir_utf8);
    if (raw.starts_with('/') || raw.starts_with('\\')) {
        return false;
    }
    const std::filesystem::path p = path_from_utf8(subdir_utf8);
    if (p.empty() || p.is_absolute() || p.has_root_name() || p.has_root_directory()) {
        return false;
    }
    for (const auto& part : p) {
        if (part.empty() || part == "." || part == "..") {
            return false;
        }
    }
    return true;
}

std::string json_escape(std::string_view input)
{
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char ch : input) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20) {
                char buf[8] { };
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                out += buf;
            }
            else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    return out;
}

std::string extract_metadata_json(const ov::Model& model)
{
    if (!model.has_rt_info("framework")) {
        return "{}";
    }
    std::string json = "{";
    bool first = true;
    try {
        const auto& fw_map = model.get_rt_info<ov::AnyMap>("framework");
        for (const auto& [key, val] : fw_map) {
            std::string str_val;
            try {
                str_val = val.as<std::string>();
            }
            catch (...) {
                continue;
            }
            if (!first) {
                json += ',';
            }
            first = false;
            json += '"';
            json += json_escape(key);
            json += "\":\"";
            json += json_escape(str_val);
            json += '"';
        }
    }
    catch (...) {
        return "{}";
    }
    json += '}';
    return json;
}

ov::Core& ensure_core_locked(RuntimeState& st)
{
    if (!st.core) {
        std::error_code ec;
        if (!st.plugins_xml.empty() && std::filesystem::exists(st.plugins_xml, ec)) {
            st.core = std::make_unique<ov::Core>(utf8_from_path(st.plugins_xml));
        }
        else {
            st.core = std::make_unique<ov::Core>();
        }
    }
    return *st.core;
}

template <typename T>
bool read_property_opt(const ov::Core& core, const std::string& device, const char* key, T& out) noexcept
{
    try {
        out = core.get_property(device, key).as<T>();
        return true;
    }
    catch (...) {
        return false;
    }
}

void query_npu_info_locked(RuntimeState& st)
{
    if (st.npu_info_queried) {
        return;
    }
    st.npu_info_queried = true;
    const auto& core = ensure_core_locked(st);
    if (!read_property_opt(core, "NPU", "FULL_DEVICE_NAME", st.npu_device_name)) {
        st.npu_device_name.clear();
    }
    uint32_t ver_num = 0;
    if (read_property_opt(core, "NPU", "NPU_DRIVER_VERSION", ver_num)) {
        st.npu_driver_version = ver_num;
        return;
    }
    std::string ver_str;
    if (read_property_opt(core, "NPU", "NPU_DRIVER_VERSION", ver_str)) {
        st.npu_driver_version = static_cast<uint32_t>(std::strtoul(ver_str.c_str(), nullptr, 10));
    }
    else {
        st.npu_driver_version = 0;
    }
}

std::string query_exec_device_summary(const ov::Core& core, const ov::CompiledModel& compiled, const std::string& device)
{
    std::string execution = device;
    try {
        execution = compiled.get_property("EXECUTION_DEVICES").as<std::string>();
    }
    catch (...) {
        execution = device;
    }

    std::string full_name;
    if (!read_property_opt(core, device, "FULL_DEVICE_NAME", full_name)) {
        full_name = "?";
    }
    return execution + " [" + full_name + "]";
}

ov::AnyMap build_compile_props(const RuntimeState& st, const char* cache_subdir_utf8)
{
    ov::AnyMap props;
    props.emplace(ov::hint::performance_mode(ov::hint::PerformanceMode::LATENCY));
    if (!st.cache_root.empty() && cache_subdir_utf8 && cache_subdir_utf8[0] != '\0' && is_safe_cache_subdir(cache_subdir_utf8)) {
        const auto subdir = st.cache_root / path_from_utf8(cache_subdir_utf8);
        std::error_code ec;
        std::filesystem::create_directories(subdir, ec);
        if (!ec) {
            props.emplace(ov::cache_dir(utf8_from_path(subdir)));
        }
    }
    return props;
}

void abandon_compiled_entry(RuntimeState& st, std::shared_ptr<CompiledEntry> entry)
{
    if (!entry) {
        return;
    }
    std::lock_guard lock(st.leak_mutex);
    if (st.abandoned.size() >= kMaxAbandonedNpuModels) {
        st.npu_unavailable.store(true, std::memory_order_relaxed);
    }
    st.abandoned.push_back(LeakedEntry { std::move(entry->model), std::move(entry->request) });
}

bool run_probe_sync(RuntimeState& st, const std::string& device, const std::filesystem::path& model_path)
{
    const bool npu = device_is_npu(device);
    if (npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
        return false;
    }

    std::unique_lock<std::timed_mutex> npu_lock(st.npu_mutex, std::defer_lock);
    if (npu && !npu_lock.try_lock()) {
        return false;
    }

    std::filesystem::path plugins_xml;
    ov::AnyMap compile_props;
    {
        std::lock_guard core_lock(st.core_mutex);
        auto& core = ensure_core_locked(st);
        const auto devices = core.get_available_devices();
        const bool listed = std::ranges::any_of(devices, [&](const std::string& d) { return d == device || d.starts_with(device + "."); });
        if (!listed) {
            return false;
        }
        if (npu) {
            query_npu_info_locked(st);
        }
        if (model_path.empty()) {
            return true;
        }
        plugins_xml = st.plugins_xml;
        compile_props = build_compile_props(st, "probe");
    }

    std::error_code ec;
    if (!std::filesystem::exists(model_path, ec)) {
        return false;
    }

    // Use a standalone ov::Core for model compile probe so a timed-out probe never holds st.core_mutex.
    std::unique_ptr<ov::Core> probe_core;
    if (!plugins_xml.empty() && std::filesystem::exists(plugins_xml, ec)) {
        probe_core = std::make_unique<ov::Core>(utf8_from_path(plugins_xml));
    }
    else {
        probe_core = std::make_unique<ov::Core>();
    }

    auto model = probe_core->read_model(utf8_from_path(model_path));
    if (!model || model->inputs().empty()) {
        return false;
    }
    auto pshape = model->input(0).get_partial_shape();
    if (pshape.rank().is_static()) {
        const size_t rank = pshape.rank().get_length();
        ov::PartialShape target;
        target.reserve(rank);
        bool reshaped = false;
        for (size_t i = 0; i < rank; ++i) {
            if (pshape[i].is_static()) {
                target.push_back(pshape[i]);
            }
            else if (i == 0) {
                target.push_back(ov::Dimension(1));
                reshaped = true;
            }
            else {
                target.push_back(pshape[i]);
            }
        }
        if (reshaped && target.is_static()) {
            model->reshape(target);
        }
    }

    auto compiled = probe_core->compile_model(model, device, compile_props);
    auto request = compiled.create_infer_request();
    (void)request;
    return true;
}

} // namespace maa_openvino::detail

namespace maa_openvino
{

MaaBackendStatus init_runtime(const char* cache_root_utf8, const char* backend_config_utf8, char* err_buf, size_t err_cap)
{
    auto& st = detail::state();
    std::lock_guard init_lock(st.init_mutex);
    std::lock_guard core_lock(st.core_mutex);

    if (cache_root_utf8 && cache_root_utf8[0] != '\0') {
        auto cache_dir = detail::path_from_utf8(cache_root_utf8);
        std::error_code ec;
        std::filesystem::create_directories(cache_dir, ec);
        if (!ec && st.cache_root.empty()) {
            st.cache_root = std::move(cache_dir);
        }
    }

    if (backend_config_utf8 && backend_config_utf8[0] != '\0' && st.plugins_xml.empty()) {
        st.plugins_xml = detail::path_from_utf8(backend_config_utf8);
    }

    try {
        detail::ensure_core_locked(st);
    }
    catch (const std::exception& e) {
        detail::write_cstr(err_buf, err_cap, e.what());
        return MAA_BACKEND_ERR_INIT_FAILED;
    }

    ++st.init_ref_count;
    return MAA_BACKEND_OK;
}

void shutdown_runtime()
{
    auto& st = detail::state();
    std::lock_guard init_lock(st.init_mutex);
    if (st.init_ref_count > 1) {
        --st.init_ref_count;
        return;
    }
    st.init_ref_count = 0;

    std::vector<std::thread> pending_threads;
    {
        std::lock_guard lock(st.probe_threads_mutex);
        pending_threads.swap(st.probe_threads);
    }
    for (auto& t : pending_threads) {
        if (t.joinable()) {
            t.join();
        }
    }

    {
        std::lock_guard lock(st.models_mutex);
        st.models.clear();
        st.next_handle = 1;
    }
    bool has_abandoned = false;
    {
        std::lock_guard lock(st.leak_mutex);
        has_abandoned = !st.abandoned.empty();
    }
    {
        std::lock_guard lock(st.core_mutex);
        // If NPU handles were intentionally leaked after a hardware/driver fault, keep ov::Core alive
        // so plugin state is not destroyed underneath abandoned CompiledModel/InferRequest objects.
        if (!has_abandoned) {
            st.core.reset();
        }
        st.cache_root.clear();
        st.plugins_xml.clear();
        st.npu_driver_version = 0;
        st.npu_device_name.clear();
        st.npu_info_queried = false;
    }
    {
        std::lock_guard lock(st.probe_cache_mutex);
        st.probe_cache.clear();
    }
    if (!has_abandoned) {
        st.npu_unavailable.store(false, std::memory_order_relaxed);
    }
}

MaaBackendStatus list_devices(MaaBackendDeviceList* out_devices, char* err_buf, size_t err_cap)
{
    if (!out_devices) {
        detail::write_cstr(err_buf, err_cap, "out_devices is null");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }
    std::memset(out_devices, 0, sizeof(*out_devices));

    auto& st = detail::state();
    std::lock_guard core_lock(st.core_mutex);
    try {
        auto& core = detail::ensure_core_locked(st);
        const auto available = core.get_available_devices();
        std::vector<std::string> reported;
        auto has_dev = [&](std::string_view name) {
            return std::ranges::any_of(available, [&](const std::string& d) {
                return d == name || d.starts_with(std::string(name) + ".");
            });
        };
        if (has_dev("CPU")) {
            reported.emplace_back("CPU");
        }
        if (has_dev("NPU")) {
            reported.emplace_back("NPU");
        }
        if (reported.empty()) {
            reported.emplace_back("CPU");
        }

        const size_t count = std::min(reported.size(), static_cast<size_t>(MAA_BACKEND_MAX_DEVICES));
        for (size_t i = 0; i < count; ++i) {
            detail::write_cstr(out_devices->device_ids[i], MAA_BACKEND_DEVICE_ID_CAP, reported[i]);
        }
        out_devices->count = count;
        return MAA_BACKEND_OK;
    }
    catch (const std::exception& e) {
        detail::write_cstr(err_buf, err_cap, e.what());
        return MAA_BACKEND_ERR_INIT_FAILED;
    }
}

MaaBackendStatus probe_device(const char* device_id_utf8, const char* model_path_utf8, char* err_buf, size_t err_cap)
{
    if (!device_id_utf8 || device_id_utf8[0] == '\0') {
        detail::write_cstr(err_buf, err_cap, "device_id_utf8 is empty");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }
    const std::string device(device_id_utf8);
    if (!detail::device_is_cpu(device) && !detail::device_is_npu(device)) {
        detail::write_cstr(err_buf, err_cap, "unsupported OpenVINO device");
        return MAA_BACKEND_ERR_NOT_SUPPORTED;
    }

    auto& st = detail::state();
    const bool npu = detail::device_is_npu(device);
    if (npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
        detail::write_cstr(err_buf, err_cap, "NPU is disabled for this process");
        return MAA_BACKEND_ERR_DEVICE_DISABLED;
    }

    const auto model_path = detail::path_from_utf8(model_path_utf8);
    const std::string cache_key = device + "|" + detail::utf8_from_path(model_path);
    {
        std::lock_guard cache_lock(st.probe_cache_mutex);
        if (auto it = st.probe_cache.find(cache_key); it != st.probe_cache.end()) {
            if (!it->second) {
                detail::write_cstr(err_buf, err_cap, "OpenVINO device probe cached failure");
                return MAA_BACKEND_ERR_PROBE_FAILED;
            }
            return MAA_BACKEND_OK;
        }
    }

    std::packaged_task<bool()> task([&st, device, model_path]() {
        try {
            return detail::run_probe_sync(st, device, model_path);
        }
        catch (...) {
            return false;
        }
    });
    std::future<bool> fut = task.get_future();
    std::thread worker(std::move(task));

    if (fut.wait_for(detail::kProbeTimeout) == std::future_status::ready) {
        if (worker.joinable()) {
            worker.join();
        }
        const bool ok = fut.get();
        {
            std::lock_guard cache_lock(st.probe_cache_mutex);
            st.probe_cache[cache_key] = ok;
        }
        if (!ok) {
            detail::write_cstr(err_buf, err_cap, "OpenVINO probe failed");
            return MAA_BACKEND_ERR_PROBE_FAILED;
        }
        return MAA_BACKEND_OK;
    }

    if (worker.joinable()) {
        std::lock_guard threads_lock(st.probe_threads_mutex);
        st.probe_threads.emplace_back(std::move(worker));
    }
    if (npu) {
        st.npu_unavailable.store(true, std::memory_order_relaxed);
    }
    {
        std::lock_guard cache_lock(st.probe_cache_mutex);
        st.probe_cache[cache_key] = false;
    }
    detail::write_cstr(err_buf, err_cap, "OpenVINO probe timed out");
    return MAA_BACKEND_ERR_PROBE_FAILED;
}

MaaBackendStatus get_device_info(const char* device_id_utf8, MaaBackendDeviceInfo* out_info, char* err_buf, size_t err_cap)
{
    if (!device_id_utf8 || device_id_utf8[0] == '\0' || !out_info) {
        detail::write_cstr(err_buf, err_cap, "invalid arguments to device_info");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }
    const std::string_view dev(device_id_utf8);
    std::memset(out_info, 0, sizeof(*out_info));

    auto& st = detail::state();
    if (detail::device_is_cpu(dev)) {
        std::lock_guard core_lock(st.core_mutex);
        try {
            auto& core = detail::ensure_core_locked(st);
            const std::string name = core.get_property("CPU", "FULL_DEVICE_NAME").as<std::string>();
            detail::write_cstr(out_info->name, MAA_BACKEND_DEVICE_NAME_CAP, name);
        }
        catch (...) {
            detail::write_cstr(out_info->name, MAA_BACKEND_DEVICE_NAME_CAP, "CPU");
        }
        out_info->available = 1;
        return MAA_BACKEND_OK;
    }

    if (detail::device_is_npu(dev)) {
        std::lock_guard core_lock(st.core_mutex);
        detail::query_npu_info_locked(st);
        detail::write_cstr(
            out_info->name,
            MAA_BACKEND_DEVICE_NAME_CAP,
            st.npu_device_name.empty() ? std::string_view("Intel NPU") : std::string_view(st.npu_device_name));
        out_info->driver_version = st.npu_driver_version;
        const bool present = !st.npu_device_name.empty() || st.npu_driver_version > 0;
        out_info->available = (present && !st.npu_unavailable.load(std::memory_order_relaxed)) ? 1 : 0;
        return MAA_BACKEND_OK;
    }

    detail::write_cstr(err_buf, err_cap, "unsupported OpenVINO device");
    return MAA_BACKEND_ERR_NOT_SUPPORTED;
}

int32_t is_device_unavailable(const char* device_id_utf8)
{
    if (device_id_utf8 && detail::device_is_npu(device_id_utf8)) {
        return detail::state().npu_unavailable.load(std::memory_order_relaxed) ? 1 : 0;
    }
    return 0;
}

void mark_device_unavailable(const char* device_id_utf8, const char* /*reason_utf8*/)
{
    if (device_id_utf8 && detail::device_is_npu(device_id_utf8)) {
        detail::state().npu_unavailable.store(true, std::memory_order_relaxed);
    }
}

MaaBackendStatus acquire_lock(const char* device_id_utf8, uint32_t timeout_ms, char* err_buf, size_t err_cap)
{
    if (!device_id_utf8 || !detail::device_is_npu(device_id_utf8)) {
        return MAA_BACKEND_OK;
    }
    auto& st = detail::state();
    if (st.npu_unavailable.load(std::memory_order_relaxed)) {
        detail::write_cstr(err_buf, err_cap, "NPU is disabled for this process");
        return MAA_BACKEND_ERR_DEVICE_DISABLED;
    }
    const uint32_t wait_ms = timeout_ms > 0 ? timeout_ms : detail::kDefaultNpuLockTimeoutMs;
    if (!st.npu_mutex.try_lock_for(std::chrono::milliseconds(wait_ms))) {
        st.npu_unavailable.store(true, std::memory_order_relaxed);
        detail::write_cstr(err_buf, err_cap, "timed out waiting for NPU lock");
        return MAA_BACKEND_ERR_LOCK_TIMEOUT;
    }
    {
        std::lock_guard owner_lock(st.npu_owner_mutex);
        st.npu_explicit_locked = true;
        st.npu_lock_owner = std::this_thread::get_id();
    }
    return MAA_BACKEND_OK;
}

void release_lock(const char* device_id_utf8)
{
    if (!device_id_utf8 || !detail::device_is_npu(device_id_utf8)) {
        return;
    }
    auto& st = detail::state();
    bool should_unlock = false;
    {
        std::lock_guard owner_lock(st.npu_owner_mutex);
        if (st.npu_explicit_locked && st.npu_lock_owner == std::this_thread::get_id()) {
            st.npu_explicit_locked = false;
            st.npu_lock_owner = { };
            should_unlock = true;
        }
    }
    if (should_unlock) {
        st.npu_mutex.unlock();
    }
}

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
    size_t err_cap)
{
    if (!model_path_utf8 || model_path_utf8[0] == '\0' || !device_id_utf8 || device_id_utf8[0] == '\0' || !out_handle) {
        detail::write_cstr(err_buf, err_cap, "invalid arguments to session_create");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }
    if ((input_shape == nullptr) != (rank == 0)) {
        detail::write_cstr(err_buf, err_cap, "input_shape and rank must both be empty or non-empty");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    *out_handle = 0;
    if (!detail::is_safe_cache_subdir(cache_subdir_utf8)) {
        detail::write_cstr(err_buf, err_cap, "cache_subdir must be a relative path without traversal");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    const std::string device(device_id_utf8);
    if (!detail::device_is_cpu(device) && !detail::device_is_npu(device)) {
        detail::write_cstr(err_buf, err_cap, "unsupported OpenVINO device");
        return MAA_BACKEND_ERR_NOT_SUPPORTED;
    }

    auto& st = detail::state();
    const bool is_npu = detail::device_is_npu(device);
    if (is_npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
        detail::write_cstr(err_buf, err_cap, "NPU is disabled for this process");
        return MAA_BACKEND_ERR_DEVICE_DISABLED;
    }

    std::unique_lock<std::timed_mutex> npu_lock(st.npu_mutex, std::defer_lock);
    if (is_npu && !npu_lock.try_lock_for(std::chrono::milliseconds(detail::kDefaultNpuLockTimeoutMs))) {
        st.npu_unavailable.store(true, std::memory_order_relaxed);
        detail::write_cstr(err_buf, err_cap, "timed out waiting for NPU lock during compile");
        return MAA_BACKEND_ERR_LOCK_TIMEOUT;
    }

    auto entry = std::make_shared<detail::CompiledEntry>();
    entry->is_npu = is_npu;

    try {
        std::string summary;
        {
            std::lock_guard core_lock(st.core_mutex);
            auto& core = detail::ensure_core_locked(st);
            const auto model_path = detail::path_from_utf8(model_path_utf8);
            auto model = core.read_model(detail::utf8_from_path(model_path));
            if (!model || model->inputs().empty()) {
                detail::write_cstr(err_buf, err_cap, "model has no inputs");
                return MAA_BACKEND_ERR_COMPILE_FAILED;
            }

            entry->metadata_json = detail::extract_metadata_json(*model);
            const ov::PartialShape native_shape = model->input(0).get_partial_shape();
            ov::PartialShape target_shape;

            if (rank > 0) {
                target_shape.reserve(rank);
                entry->input_shape.reserve(rank);
                for (size_t i = 0; i < rank; ++i) {
                    if (input_shape[i] < 0) {
                        detail::write_cstr(err_buf, err_cap, "input shape dimensions must be non-negative");
                        return MAA_BACKEND_ERR_INVALID_ARG;
                    }
                    entry->input_shape.push_back(input_shape[i]);
                    target_shape.push_back(input_shape[i] == 0 ? ov::Dimension::dynamic() : ov::Dimension(input_shape[i]));
                }
            }
            else {
                if (!native_shape.rank().is_static()) {
                    detail::write_cstr(err_buf, err_cap, "model input rank is dynamic");
                    return MAA_BACKEND_ERR_COMPILE_FAILED;
                }
                const size_t nrank = static_cast<size_t>(native_shape.rank().get_length());
                target_shape.reserve(nrank);
                entry->input_shape.reserve(nrank);
                for (size_t i = 0; i < nrank; ++i) {
                    if (native_shape[i].is_static()) {
                        const int64_t val = native_shape[i].get_length();
                        entry->input_shape.push_back(val);
                        target_shape.push_back(native_shape[i]);
                    }
                    else if (i == 0) {
                        entry->input_shape.push_back(1);
                        target_shape.push_back(ov::Dimension(1));
                    }
                    else {
                        entry->input_shape.push_back(0);
                        target_shape.push_back(ov::Dimension::dynamic());
                    }
                }
            }

            if (native_shape != target_shape) {
                model->reshape(target_shape);
            }

            const auto props = detail::build_compile_props(st, cache_subdir_utf8);
            entry->model = core.compile_model(model, device, props);
            summary = detail::query_exec_device_summary(core, entry->model, device);
        }

        entry->request = entry->model.create_infer_request();
        detail::write_cstr(exec_device_buf, exec_device_cap, summary);

        std::lock_guard models_lock(st.models_mutex);
        const MaaBackendSessionHandle handle = st.next_handle++;
        st.models.emplace(handle, std::move(entry));
        *out_handle = handle;
        return MAA_BACKEND_OK;
    }
    catch (const std::exception& e) {
        if (is_npu && entry->model) {
            detail::abandon_compiled_entry(st, std::move(entry));
        }
        detail::write_cstr(err_buf, err_cap, e.what());
        return MAA_BACKEND_ERR_COMPILE_FAILED;
    }
}

MaaBackendStatus run_infer(
    MaaBackendSessionHandle handle,
    const MaaBackendTensorView* input,
    MaaBackendOutputBuffer* output,
    int32_t caller_holds_lock,
    char* err_buf,
    size_t err_cap)
{
    if (!handle || !input || !input->data || !input->shape || input->rank == 0 || !output) {
        detail::write_cstr(err_buf, err_cap, "invalid arguments to session_infer");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    auto& st = detail::state();
    std::shared_ptr<detail::CompiledEntry> entry;
    {
        std::lock_guard lock(st.models_mutex);
        if (auto it = st.models.find(handle); it != st.models.end()) {
            entry = it->second;
        }
    }
    if (!entry) {
        detail::write_cstr(err_buf, err_cap, "invalid session handle");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    if (entry->is_npu && st.npu_unavailable.load(std::memory_order_relaxed)) {
        detail::write_cstr(err_buf, err_cap, "NPU is disabled for this process");
        return MAA_BACKEND_ERR_DEVICE_DISABLED;
    }

    std::unique_lock<std::timed_mutex> npu_lock(st.npu_mutex, std::defer_lock);
    if (entry->is_npu && caller_holds_lock == 0) {
        if (!npu_lock.try_lock_for(std::chrono::milliseconds(detail::kDefaultNpuLockTimeoutMs))) {
            st.npu_unavailable.store(true, std::memory_order_relaxed);
            detail::write_cstr(err_buf, err_cap, "timed out waiting for NPU lock during infer");
            return MAA_BACKEND_ERR_LOCK_TIMEOUT;
        }
    }

    try {
        std::lock_guard infer_lock(entry->infer_mutex);
        ov::Shape shape;
        shape.reserve(input->rank);
        size_t expected = 1;
        for (size_t i = 0; i < input->rank; ++i) {
            if (input->shape[i] <= 0) {
                detail::write_cstr(err_buf, err_cap, "runtime input tensor shape must be positive");
                return MAA_BACKEND_ERR_INVALID_ARG;
            }
            const auto dim = static_cast<size_t>(input->shape[i]);
            shape.push_back(dim);
            expected *= dim;
        }
        if (input->element_count != expected) {
            detail::write_cstr(err_buf, err_cap, "input element_count does not match shape");
            return MAA_BACKEND_ERR_INVALID_ARG;
        }

        ov::Tensor input_tensor(ov::element::f32, shape, const_cast<float*>(input->data));
        entry->request.set_input_tensor(input_tensor);
        entry->request.infer();

        const ov::Tensor out_tensor = entry->request.get_output_tensor();
        const ov::Shape out_shape = out_tensor.get_shape();
        if (out_shape.size() > MAA_BACKEND_MAX_OUTPUT_RANK) {
            detail::write_cstr(err_buf, err_cap, "output rank exceeds MAA_BACKEND_MAX_OUTPUT_RANK");
            return MAA_BACKEND_ERR_INFER_FAILED;
        }

        const size_t elem_count = out_tensor.get_size();
        if (elem_count > output->capacity) {
            float* new_buf = static_cast<float*>(std::realloc(output->data, elem_count * sizeof(float)));
            if (!new_buf) {
                detail::write_cstr(err_buf, err_cap, "out of memory allocating output buffer");
                return MAA_BACKEND_ERR_INFER_FAILED;
            }
            output->data = new_buf;
            output->capacity = elem_count;
        }

        if (elem_count > 0) {
            std::memcpy(output->data, out_tensor.data<const float>(), elem_count * sizeof(float));
        }
        output->element_count = elem_count;
        output->rank = out_shape.size();
        for (size_t i = 0; i < out_shape.size(); ++i) {
            output->shape[i] = static_cast<int64_t>(out_shape[i]);
        }
        return MAA_BACKEND_OK;
    }
    catch (const std::exception& e) {
        if (entry->is_npu) {
            st.npu_unavailable.store(true, std::memory_order_relaxed);
        }
        detail::write_cstr(err_buf, err_cap, e.what());
        return MAA_BACKEND_ERR_INFER_FAILED;
    }
}

MaaBackendStatus
    get_session_input_shape(MaaBackendSessionHandle handle, int64_t* out_shape, size_t* in_out_rank, char* err_buf, size_t err_cap)
{
    if (!handle || !in_out_rank) {
        detail::write_cstr(err_buf, err_cap, "invalid arguments to session_input_shape");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    auto& st = detail::state();
    std::shared_ptr<detail::CompiledEntry> entry;
    {
        std::lock_guard lock(st.models_mutex);
        if (auto it = st.models.find(handle); it != st.models.end()) {
            entry = it->second;
        }
    }
    if (!entry) {
        detail::write_cstr(err_buf, err_cap, "invalid session handle");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    const size_t required = entry->input_shape.size();
    const size_t provided = *in_out_rank;
    *in_out_rank = required;
    if (!out_shape || provided < required) {
        detail::write_cstr(err_buf, err_cap, "input shape buffer too small");
        return MAA_BACKEND_ERR_BUFFER_TOO_SMALL;
    }

    if (required > 0) {
        std::memcpy(out_shape, entry->input_shape.data(), required * sizeof(int64_t));
    }
    return MAA_BACKEND_OK;
}

MaaBackendStatus
    get_session_metadata_json(MaaBackendSessionHandle handle, char* out_json_utf8, size_t* in_out_size, char* err_buf, size_t err_cap)
{
    if (!handle || !in_out_size) {
        detail::write_cstr(err_buf, err_cap, "invalid arguments to session_metadata");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    auto& st = detail::state();
    std::shared_ptr<detail::CompiledEntry> entry;
    {
        std::lock_guard lock(st.models_mutex);
        if (auto it = st.models.find(handle); it != st.models.end()) {
            entry = it->second;
        }
    }
    if (!entry) {
        detail::write_cstr(err_buf, err_cap, "invalid session handle");
        return MAA_BACKEND_ERR_INVALID_ARG;
    }

    const size_t required = entry->metadata_json.size() + 1;
    const size_t provided = *in_out_size;
    *in_out_size = required;
    if (!out_json_utf8 || provided < required) {
        detail::write_cstr(err_buf, err_cap, "metadata buffer too small");
        return MAA_BACKEND_ERR_BUFFER_TOO_SMALL;
    }

    std::memcpy(out_json_utf8, entry->metadata_json.c_str(), required);
    return MAA_BACKEND_OK;
}

void free_output_buffer(MaaBackendOutputBuffer* output)
{
    if (!output) {
        return;
    }
    std::free(output->data);
    output->data = nullptr;
    output->element_count = 0;
    output->capacity = 0;
    output->rank = 0;
    std::memset(output->shape, 0, sizeof(output->shape));
}

void release_session(MaaBackendSessionHandle handle, int32_t abandon_if_exclusive)
{
    if (!handle) {
        return;
    }
    auto& st = detail::state();
    std::shared_ptr<detail::CompiledEntry> entry;
    {
        std::lock_guard lock(st.models_mutex);
        if (auto it = st.models.find(handle); it != st.models.end()) {
            entry = std::move(it->second);
            st.models.erase(it);
        }
    }
    if (entry && entry->is_npu && abandon_if_exclusive != 0) {
        detail::abandon_compiled_entry(st, std::move(entry));
    }
}

} // namespace maa_openvino
