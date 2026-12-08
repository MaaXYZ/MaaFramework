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
    constexpr std::string_view kDeviceTempDir = "/data/local/tmp/";
    if (extension.empty() || extension.front() != '.' || extension.size() > 8
        || !std::ranges::all_of(extension.substr(1), [](unsigned char ch) { return std::isalnum(ch) != 0; })) {
        LogError << "invalid HDC temporary file extension" << VAR(extension);
        return std::nullopt;
    }

    std::error_code error;
    const auto host_dir = std::filesystem::temp_directory_path(error);
    if (error || host_dir.empty()) {
        LogError << "failed to locate the host temporary directory" << VAR(error);
        return std::nullopt;
    }

    const std::string basename = std::format("maa_hdc_{}_{}{}", current_process_id(), next_temp_id(), extension);
    HdcTempFile file { .device_path = std::string(kDeviceTempDir) + basename, .host_path = host_dir / basename };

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
    const bool received = connection_.run({ "file", "recv", file.device_path, MAA_NS::path_to_utf8_string(file.host_path) }, 60s, output);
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
