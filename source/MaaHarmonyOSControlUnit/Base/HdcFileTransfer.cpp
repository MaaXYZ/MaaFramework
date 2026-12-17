// Derived in part from hmnextauto / hmdriver2, Copyright (c) 2024 matrixer, MIT License
#include "HdcFileTransfer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <format>
#include <limits>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "Base/HdcOutput.h"
#include "General/HdcConnection.h"
#include "MaaUtils/File.hpp"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

using namespace std::chrono_literals;

namespace
{
constexpr std::string_view kDeviceTempDir = "/data/local/tmp/";

unsigned long current_process_id()
{
#ifdef _WIN32
    return static_cast<unsigned long>(_getpid());
#else
    return static_cast<unsigned long>(::getpid());
#endif
}

uint64_t next_temp_id()
{
    static std::atomic_uint64_t counter = 0;
    return counter.fetch_add(1, std::memory_order_relaxed);
}

bool valid_extension(std::string_view extension)
{
    return !extension.empty() && extension.front() == '.' && extension.size() <= 8
           && std::ranges::all_of(extension.substr(1), [](unsigned char ch) { return std::isalnum(ch) != 0; });
}

bool valid_slot_tag(std::string_view tag)
{
    return !tag.empty() && tag.size() <= 8 && std::ranges::all_of(tag, [](unsigned char ch) { return std::isalnum(ch) != 0 || ch == '_'; });
}

// Convert to native separators and collapse redundant duplicates without
// calling lexically_normal(), which folds `..` across symlinks and can change
// the target directory (for example `/a/link/../tmp` when `/a/link -> /b/child`).
std::filesystem::path normalize_native_path(std::filesystem::path path)
{
    path.make_preferred();
    const auto& native = path.native();
#ifdef _WIN32
    constexpr auto kSep = L'\\';
    // Keep a leading `\\` for UNC and `\\?\` extended-length paths intact.
    const size_t min_collapse_index = native.starts_with(L"\\\\") ? 2 : 0;
#else
    constexpr auto kSep = '/';
    constexpr size_t min_collapse_index = 0;
#endif
    std::filesystem::path::string_type collapsed;
    collapsed.reserve(native.size());
    for (size_t i = 0; i < native.size(); ++i) {
        const auto ch = native[i];
        if (ch == kSep && i >= min_collapse_index && !collapsed.empty() && collapsed.back() == kSep) {
            continue;
        }
        collapsed.push_back(ch);
    }
    return std::filesystem::path(std::move(collapsed));
}

std::optional<std::filesystem::path> host_temp_directory()
{
    std::error_code error;
    auto host_dir = std::filesystem::temp_directory_path(error);
    if (error || host_dir.empty()) {
        LogError << "failed to locate the host temporary directory" << VAR(error);
        return std::nullopt;
    }
    if (!host_dir.is_absolute()) {
        host_dir = std::filesystem::absolute(host_dir, error);
        if (error || host_dir.empty()) {
            LogError << "failed to resolve the host temporary directory" << VAR(error);
            return std::nullopt;
        }
    }
    return normalize_native_path(std::move(host_dir));
}

// Windows hdc only treats drive-letter (`X:\...`) and UNC (`\\...`) paths with
// native backslashes as absolute; the generic UTF-8 path helper converts `\`
// to `/`, causing hdc to join the path onto its own working directory and fail.
std::string host_path_for_hdc(const std::filesystem::path& host_path)
{
    return MAA_NS::from_osstring(normalize_native_path(host_path).native());
}
}

MAA_CTRL_UNIT_NS_BEGIN

HdcFileTransfer::HdcFileTransfer(const HdcConnection& connection)
    : connection_(connection)
{
}

HdcFileTransfer::~HdcFileTransfer()
{
    cleanup();
}

std::optional<HdcTempFile> HdcFileTransfer::make_temp_file(std::string_view extension)
{
    if (!valid_extension(extension)) {
        LogError << "invalid HDC temporary file extension" << VAR(extension);
        return std::nullopt;
    }

    const auto host_dir = host_temp_directory();
    if (!host_dir) {
        return std::nullopt;
    }

    const std::string basename = std::format("maa_hdc_{}_{}{}", current_process_id(), next_temp_id(), extension);
    HdcTempFile file { .device_path = std::string(kDeviceTempDir) + basename, .host_path = *host_dir / basename };

    std::error_code error;
    std::filesystem::remove(file.host_path, error);
    if (error) {
        LogError << "failed to remove a stale host temporary file" << VAR(file.host_path) << VAR(error);
        return std::nullopt;
    }

    {
        std::lock_guard lock(mutex_);
        temp_files_.emplace(file.device_path, file.host_path);
    }
    return file;
}

std::optional<HdcTempFile> HdcFileTransfer::make_slot_file(uint64_t instance_id, std::string_view tag, std::string_view extension)
{
    if (!valid_slot_tag(tag)) {
        LogError << "invalid HDC slot tag" << VAR(tag);
        return std::nullopt;
    }
    if (!valid_extension(extension)) {
        LogError << "invalid HDC slot extension" << VAR(extension);
        return std::nullopt;
    }

    const auto host_dir = host_temp_directory();
    if (!host_dir) {
        return std::nullopt;
    }

    const std::string basename = std::format("maa_hdc_{}_{}_{}{}", current_process_id(), instance_id, tag, extension);
    HdcTempFile file { .device_path = std::string(kDeviceTempDir) + basename, .host_path = *host_dir / basename };

    std::error_code error;
    std::filesystem::remove(file.host_path, error);
    if (error) {
        // Do not hand a path we could not clean to `hdc file recv`: a stale entry
        // (possibly a symlink planted by another local process) could redirect
        // the write. Abort the allocation instead and let the caller fall back.
        LogError << "failed to clear a stale host slot file; aborting the slot" << VAR(file.host_path) << VAR(error);
        return std::nullopt;
    }

    {
        std::lock_guard lock(mutex_);
        temp_files_.insert_or_assign(file.device_path, file.host_path);
    }
    return file;
}

bool HdcFileTransfer::recv(const HdcTempFile& file, std::vector<uint8_t>& content)
{
    content.clear();

    std::error_code error;
    std::filesystem::remove(file.host_path, error);
    if (error) {
        LogError << "failed to clear the HDC receive destination" << VAR(file.host_path) << VAR(error);
        remove(file);
        return false;
    }

    std::string output;
    const bool received = connection_.run({ "file", "recv", file.device_path, host_path_for_hdc(file.host_path) }, 60s, output);
    if (!received || !hdc_output::transfer_ok(output)) {
        LogError << "failed to receive an HDC temporary file" << VAR(file.device_path) << VAR(received) << VAR(output);
        remove(file);
        return false;
    }

    const bool regular_file = std::filesystem::is_regular_file(file.host_path, error);
    const auto file_size = regular_file && !error ? std::filesystem::file_size(file.host_path, error) : 0;
    if (error || !regular_file || file_size == 0 || file_size > std::numeric_limits<size_t>::max()) {
        LogError << "HDC file recv did not create a nonempty regular file" << VAR(file.host_path) << VAR(file_size) << VAR(error);
        remove(file);
        return false;
    }

    content = MAA_NS::read_file<std::vector<uint8_t>>(file.host_path);
    const bool read_ok = !content.empty() && content.size() == file_size;
    if (!read_ok) {
        LogError << "failed to read the complete received HDC file" << VAR(file.host_path) << VAR(file_size) << VAR(content.size());
    }

    remove(file);
    return read_ok;
}

bool HdcFileTransfer::recv_keep_device(const HdcTempFile& file, std::vector<uint8_t>& content)
{
    content.clear();

    std::error_code error;
    std::filesystem::remove(file.host_path, error);
    if (error) {
        LogError << "failed to clear the HDC receive destination" << VAR(file.host_path) << VAR(error);
        remove(file);
        return false;
    }

    std::string output;
    const bool received = connection_.run({ "file", "recv", file.device_path, host_path_for_hdc(file.host_path) }, 60s, output);
    if (!received || !hdc_output::transfer_ok(output)) {
        LogError << "failed to receive an HDC temporary file" << VAR(file.device_path) << VAR(received) << VAR(output);
        remove(file);
        return false;
    }

    const bool regular_file = std::filesystem::is_regular_file(file.host_path, error);
    const auto file_size = regular_file && !error ? std::filesystem::file_size(file.host_path, error) : 0;
    if (error || !regular_file || file_size == 0 || file_size > std::numeric_limits<size_t>::max()) {
        LogError << "HDC file recv did not create a nonempty regular file" << VAR(file.host_path) << VAR(file_size) << VAR(error);
        remove(file);
        return false;
    }

    content = MAA_NS::read_file<std::vector<uint8_t>>(file.host_path);
    const bool read_ok = !content.empty() && content.size() == file_size;
    if (!read_ok) {
        LogError << "failed to read the complete received HDC file" << VAR(file.host_path) << VAR(file_size) << VAR(content.size());
    }

    // The device-side slot is intentionally kept for reuse; only the host copy
    // is removed immediately (microseconds, no extra hdc process). If the host
    // copy cannot be removed the frame is not considered received: route it
    // through the normal cleanup so the slot registration can be retried.
    std::filesystem::remove(file.host_path, error);
    if (error) {
        LogError << "failed to remove the received host file" << VAR(file.host_path) << VAR(error);
        remove(file);
        return false;
    }

    if (!read_ok) {
        remove(file);
        return false;
    }
    return true;
}

void HdcFileTransfer::mark_clean(const HdcTempFile& file)
{
    std::error_code error;
    std::filesystem::remove(file.host_path, error);
    if (error) {
        // Keep the registration so destructor/inactive() cleanup can retry the
        // host-side deletion instead of leaking the temporary file.
        LogError << "failed to remove the host slot file; keeping it registered" << VAR(file.host_path) << VAR(error);
        return;
    }
    std::lock_guard lock(mutex_);
    temp_files_.erase(file.device_path);
}

void HdcFileTransfer::remove(const HdcTempFile& file)
{
    std::error_code error;
    std::filesystem::remove(file.host_path, error);
    const bool host_removed = !error;
    if (error) {
        LogWarn << "failed to remove the host HDC temporary file" << VAR(file.host_path) << VAR(error);
    }

    std::string output;
    const bool command_ok = connection_.run_shell("rm -f " + hdc_output::shell_quote(file.device_path), 20s, output);
    const bool device_removed = command_ok && !hdc_output::has_failure_marker(output);
    if (!device_removed) {
        LogWarn << "failed to remove the device HDC temporary file; keeping it registered for cleanup" << VAR(file.device_path)
                << VAR(command_ok) << VAR(output);
    }

    if (!host_removed || !device_removed) {
        return;
    }

    std::lock_guard lock(mutex_);
    temp_files_.erase(file.device_path);
}

void HdcFileTransfer::cleanup()
{
    std::vector<HdcTempFile> files;
    {
        std::lock_guard lock(mutex_);
        files.reserve(temp_files_.size());
        for (const auto& [device_path, host_path] : temp_files_) {
            files.push_back({ .device_path = device_path, .host_path = host_path });
        }
    }

    for (const auto& file : files) {
        remove(file);
    }
}

MAA_CTRL_UNIT_NS_END
