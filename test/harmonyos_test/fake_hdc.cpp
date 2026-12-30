#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <meojson/json.hpp>
#include <opencv2/imgproc.hpp>

#include "HostPathCheck.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/Platform.h"

#ifdef _WIN32
#include "MaaUtils/SafeWindows.hpp"

#include <fcntl.h>
#include <io.h>
#include <process.h>
#else
#include <unistd.h>
#endif

using namespace std::chrono_literals;

namespace
{
constexpr std::string_view kDeviceTempDir = "/data/local/tmp/";
constexpr std::string_view kBundle = "com.example.app";
constexpr std::string_view kInlineMarker = "__MAA_SNAP_BEGIN__";
constexpr std::string_view kInlineBeginOutput = "__MAA_SNAP_BEGIN__\n";
constexpr std::string_view kInlineEndOutput = "__MAA_SNAP_END__\n";
constexpr std::string_view kInlineScreencapMarker = "__MAA_CAP_BEGIN__";
constexpr std::string_view kInlineScreencapBeginOutput = "__MAA_CAP_BEGIN__\n";
constexpr std::string_view kInlineScreencapEndOutput = "__MAA_CAP_END__\n";

constexpr std::initializer_list<std::string_view> kScenarios = {
    "connect",
    "connect_none_method",
    "connect_log_clean",
    "auto_single",
    "auto_empty",
    "auto_multiple",
    "offline",
    "connect_timeout",
    "monitor_exit",
    "disconnect_monitor_exit_fail_fast",
    "find_device",
    "find_device_unauthorized",
    "find_device_permission_denied",
    "find_device_large_output",
    "find_device_descendant_holds_stdout",
    "snapshot",
    "screencap",
    "fallback",
    "recv_failure",
    "decode_failure",
    "input",
    "unmapped_key",
    "activity",
    "activity_failure",
    "shell_errors",
    "shell_timeout",
    "missing_path",
    "path_with_spaces",
    "activity_recovery",
    "find_device_failure",
    "find_device_exit_empty",
    "find_device_help_output",
    "framework_sequential_tasks",
    "geometry_aspect_change",
    "geometry_runtime_resolution",
    "geometry_smart_resolution",
    "geometry_transient_failure",
    "geometry_persistent_failure",
    "geometry_late_physical_size",
    "geometry_stale_layout_transition",
    "geometry_orientation_flip",
    "geometry_same_aspect_stale_transition",
    "geometry_runtime_smart_resolution_toggle",
    "pipeline",
    "screencap_inline_success",
    "screencap_inline_corrupt_fallback_and_trip",
    "screencap_inline_transient_both_fail_no_trip",
    "screencap_slot_reuse_and_cleanup",
    "screencap_slot_failure_no_stale_frame",
    "file_recv_host_path",
    "screencap_png_inline_success",
    "screencap_png_inline_corrupt_fallback_and_trip",
    "screencap_png_inline_transient_both_fail_no_trip",
    "tcp_auto_tconn_recover",
    "tcp_tconn_failure_fast",
    "tcp_online_no_tconn",
};

// The "pipeline" scenario renders a deterministic 1128x2444 physical frame with
// a white block at [508, 1166, 112, 112] (black dot centered inside). After the
// framework scales it to a 720x1560 target, the block sits at [324, 744, 72, 72]
// and its center (360, 780) maps back to the physical center (564, 1222).
constexpr int kPipelineWidth = 1128;
constexpr int kPipelineHeight = 2444;
constexpr int kPipelineBlockX = 508;
constexpr int kPipelineBlockY = 1166;
constexpr int kPipelineBlockSize = 112;
constexpr int kPipelineDotOffset = 44;
constexpr int kPipelineDotSize = 25;

long long current_process_id()
{
#ifdef _WIN32
    return static_cast<long long>(_getpid());
#else
    return static_cast<long long>(::getpid());
#endif
}

std::string environment(const char* name)
{
#ifdef _WIN32
    const auto wide_name = MAA_NS::to_u16(name);
    wchar_t* buffer = nullptr;
    size_t size = 0;
    if (::_wdupenv_s(&buffer, &size, wide_name.c_str()) != 0 || buffer == nullptr) {
        return { };
    }
    std::string value = MAA_NS::from_u16(buffer);
    std::free(buffer);
    return value;
#else
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string { };
#endif
}

bool log_argv(const std::filesystem::path& root, const std::vector<std::string>& argv)
{
    json::array args;
    for (size_t index = 1; index < argv.size(); ++index) {
        args.emplace_back(argv[index]);
    }
    const json::object record { { "argv", std::move(args) } };
    const std::string line = json::value(record).dumps() + '\n';
#ifdef _WIN32
    // Monitor and command processes can log concurrently. Append each record at
    // the kernel-selected EOF instead of seeking to EOF in the CRT.
    const auto path = root / "argv.jsonl";
    HANDLE log = ::CreateFileW(
        path.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (log == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const BOOL ok = ::WriteFile(log, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    ::CloseHandle(log);
    return ok && written == line.size();
#else
    std::ofstream log(root / "argv.jsonl", std::ios::binary | std::ios::app);
    log.write(line.data(), static_cast<std::streamsize>(line.size()));
    log.flush();
    return log.good();
#endif
}

std::optional<std::string> quoted_argument(std::string_view command, std::string_view prefix)
{
    if (!command.starts_with(prefix) || command.size() <= prefix.size() + 1 || command.back() != '\'') {
        return std::nullopt;
    }
    return std::string(command.substr(prefix.size(), command.size() - prefix.size() - 1));
}

std::optional<std::filesystem::path> map_device_path(const std::filesystem::path& root, std::string_view remote)
{
    if (!remote.starts_with(kDeviceTempDir)) {
        return std::nullopt;
    }
    const auto basename = remote.substr(kDeviceTempDir.size());
    if (basename.empty() || basename == "." || basename == ".." || basename.find_first_of("/\\:") != std::string_view::npos) {
        return std::nullopt;
    }
    return root / "device" / MAA_NS::path(std::string(basename));
}

bool write_bytes(const std::filesystem::path& path, std::string_view bytes)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    return !output.fail();
}

bool write_image(const std::filesystem::path& path, const cv::Size& size)
{
    const cv::Mat image(size.height, size.width, CV_8UC3, cv::Scalar(17, 42, 93));
    return MAA_NS::imwrite(path, image);
}

bool write_pipeline_image(const std::filesystem::path& path)
{
    cv::Mat image(kPipelineHeight, kPipelineWidth, CV_8UC3, cv::Scalar(0, 0, 0));
    cv::rectangle(
        image,
        cv::Rect(kPipelineBlockX, kPipelineBlockY, kPipelineBlockSize, kPipelineBlockSize),
        cv::Scalar(255, 255, 255),
        cv::FILLED);
    cv::rectangle(
        image,
        cv::Rect(kPipelineBlockX + kPipelineDotOffset, kPipelineBlockY + kPipelineDotOffset, kPipelineDotSize, kPipelineDotSize),
        cv::Scalar(0, 0, 0),
        cv::FILLED);
    return MAA_NS::imwrite(path, image);
}

bool write_capture_image(const std::filesystem::path& path, const cv::Size& size, std::string_view scenario)
{
    if (scenario == "pipeline") {
        return write_pipeline_image(path);
    }
    return write_image(path, size);
}

// Geometry scenarios drive the fake device through control files in the
// sandbox: when absent, the original fixed 10x20 raw and 20x40 physical sizes
// keep every existing case deterministic.
std::optional<cv::Size> read_size_control(const std::filesystem::path& root, std::string_view name)
{
    std::ifstream input(root / MAA_NS::path(std::string(name)));
    if (!input) {
        return std::nullopt;
    }
    int width = 0;
    int height = 0;
    char separator = 0;
    input >> width >> separator >> height;
    if (!input || separator != 'x' || width <= 0 || height <= 0 || width > 8192 || height > 8192) {
        return std::nullopt;
    }
    return cv::Size(width, height);
}

bool control_flag(const std::filesystem::path& root, std::string_view name)
{
    std::error_code error;
    return std::filesystem::exists(root / MAA_NS::path(std::string(name)), error) && !error;
}

int remove_device_path(const std::filesystem::path& root, const std::filesystem::path& path)
{
    // One-shot device-side removal failure: the file stays on the device so the
    // control unit keeps it registered and inactive()/connect() must retry it.
    if (control_flag(root, "rm-fail-once")) {
        std::error_code flag_error;
        std::filesystem::remove(root / "rm-fail-once", flag_error);
        std::cout << "[Fail]Error removing file\n";
        return 0;
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    if (error) {
        std::cerr << "fake hdc could not remove the requested file\n";
        return 65;
    }
    return 0;
}

void close_stdout()
{
    std::cout.flush();
#ifdef _WIN32
    _close(_fileno(stdout));
#else
    ::close(STDOUT_FILENO);
#endif
}

void spawn_stdout_holder_descendant(int hold_ms)
{
#ifdef _WIN32
    std::wstring self_path(MAX_PATH, L'\0');
    DWORD len = ::GetModuleFileNameW(nullptr, self_path.data(), static_cast<DWORD>(self_path.size()));
    while (len == self_path.size() && ::GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        self_path.resize(self_path.size() * 2);
        len = ::GetModuleFileNameW(nullptr, self_path.data(), static_cast<DWORD>(self_path.size()));
    }
    if (len == 0) {
        return;
    }
    self_path.resize(len);

    std::wstring cmd = L"\"" + self_path + L"\" --hold-stdout-ms " + std::to_wstring(hold_ms);
    STARTUPINFOW startup { };
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = ::GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION info { };
    if (::CreateProcessW(self_path.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info)) {
        ::CloseHandle(info.hThread);
        ::CloseHandle(info.hProcess);
    }
#else
    const pid_t pid = ::fork();
    if (pid == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(hold_ms));
        ::_exit(0);
    }
#endif
}

int list_targets(const std::filesystem::path& root, std::string_view scenario)
{
    if (control_flag(root, "list-empty-once")) {
        std::error_code flag_error;
        std::filesystem::remove(root / "list-empty-once", flag_error);
        return 0;
    }
    if (scenario == "find_device_help_output") {
        // A failing/incompatible hdc printing usage text: no recognized error
        // marker, and the first word must not be mistaken for a device serial.
        std::cout << "Usage: hdc [options] command\n  -t <serial>  target device\n";
        return 65;
    }
    if (scenario == "find_device_exit_empty") {
        // A hard failure without any stdout: the finder must report "hdc
        // unavailable" (false) instead of an empty online list.
        return 65;
    }
    if (scenario == "find_device_permission_denied") {
        std::cout << "Permission denied\n";
        return 65;
    }
    if (scenario == "find_device_unauthorized") {
        std::cout << "ABC123 Unauthorized\nfake-alpha\nOFF999 Offline\nfake-beta\tUSB\tConnected\tlocalhost\thdc\n";
        return 0;
    }
    if (scenario == "find_device_large_output") {
        // > 80 KiB output to ensure streaming pipe reads never deadlock on a
        // full OS pipe buffer (Windows pipe buffer is 64 KiB).
        for (int index = 0; index < 1100; ++index) {
            std::cout << "[Info] padding-0123456789012345678901234567890123456789012345678901234567890123456789\n";
        }
        std::cout << "fake-alpha\nfake-beta\n";
        return 0;
    }
    if (scenario == "find_device_descendant_holds_stdout") {
        std::cout << "fake-alpha\n" << std::flush;
        spawn_stdout_holder_descendant(12000);
        return 0;
    }
    if (scenario == "find_device_failure") {
        std::cout << "[Fail]Error listing targets\n";
    }
    else if (scenario == "auto_empty") {
        std::cout << "[Empty]\n";
    }
    else if (scenario == "auto_multiple") {
        std::cout << "fake-a\nfake-b\n";
    }
    else if (scenario == "auto_single") {
        std::cout << "fake-auto\n";
    }
    else if (scenario == "find_device") {
        std::cout << "fake-alpha\n\nfake-beta extra\n[Empty]\n";
    }
    else {
        std::cout << "fake-device\n";
    }
    return 0;
}

int receive_file(const std::filesystem::path& root, std::string_view scenario, const std::vector<std::string>& args)
{
    if (args.size() != 4 || args[0] != "file" || args[1] != "recv") {
        return 64;
    }
    const auto remote = map_device_path(root, args[2]);
#ifdef _WIN32
    if (!harmonyos_test::is_windows_native_absolute_path(args[3])) {
        std::cout << "[Fail]Error opening file: no such file or directory, path:" << args[3] << '\n';
        return 0;
    }
#endif
    const auto host = MAA_NS::path(args[3]);
    if (!remote || !host.is_absolute() || host.filename() != remote->filename()) {
        return 64;
    }
    if (scenario == "recv_failure") {
        std::cout << "[Fail]Error opening file\n";
        return 0;
    }
    // One-shot receive failure used by the transient inline-fallback case: the
    // inline path is already broken this frame, so both capture paths fail once
    // without disabling the fast path for the session.
    if (control_flag(root, "recv-fail-once")) {
        std::error_code flag_error;
        std::filesystem::remove(root / "recv-fail-once", flag_error);
        std::cout << "[Fail]Error opening file\n";
        return 0;
    }

    std::error_code error;
    if (!std::filesystem::is_regular_file(*remote, error) || error) {
        std::cout << "[Fail]Error opening file\n";
        return 0;
    }
    if (!std::filesystem::copy_file(*remote, host, std::filesystem::copy_options::overwrite_existing, error) || error) {
        std::cerr << "fake hdc could not copy the requested file\n";
        return 65;
    }
    std::cout << "File transfer finished\n";
    return 0;
}

std::optional<std::string> inline_quoted_path(std::string_view command, std::string_view prefix)
{
    if (!command.starts_with(prefix)) {
        return std::nullopt;
    }
    const auto end = command.find('\'', prefix.size());
    if (end == std::string::npos || end <= prefix.size()) {
        return std::nullopt;
    }
    return std::string(command.substr(prefix.size(), end - prefix.size()));
}

std::optional<std::string> inline_snapshot_path(const std::string& command)
{
    return inline_quoted_path(command, "snapshot_display -f '");
}

std::optional<std::string> inline_screencap_path(const std::string& command)
{
    return inline_quoted_path(command, "uitest screenCap -p '");
}

int run_inline_snapshot(const std::filesystem::path& root, std::string_view scenario, const std::string& command)
{
    // Validate the full production command shape: an incomplete inline command
    // (missing cat/end sentinel/rm or the trailing `; true`) must not be able to
    // pass the tests that only count markers.
    const std::string shape = command;
    const bool complete = shape.find("cat '") != std::string::npos && shape.find("__MAA_SNAP_END__") != std::string::npos
                          && shape.find("rm -f '") != std::string::npos && shape.ends_with("; true");
    if (!complete) {
        std::cerr << "fake hdc received an incomplete inline snapshot command\n";
        return 64;
    }
    const auto remote = inline_snapshot_path(command);
    const auto path = remote ? map_device_path(root, *remote) : std::nullopt;
    if (!path || path->extension() != ".jpeg") {
        std::cerr << "fake hdc could not parse the inline snapshot command\n";
        return 64;
    }

    if (scenario == "fallback" || control_flag(root, "snapshot-fail")) {
        std::cout << "[Fail]snapshot unavailable\n";
        return remove_device_path(root, *path);
    }

    const cv::Size default_size = scenario == "pipeline" ? cv::Size(kPipelineWidth, kPipelineHeight) : cv::Size(10, 20);
    const cv::Size size = read_size_control(root, "snapshot-size").value_or(default_size);
    if (!write_capture_image(*path, size, scenario)) {
        return 65;
    }

    std::cout << "success: snapshot display 0 width: 10, height: 20\n";
    std::cout << kInlineBeginOutput;
    if (scenario == "recv_failure" || control_flag(root, "inline-corrupt")) {
        std::cout << "corrupt payload";
    }
    else {
        std::ifstream input(*path, std::ios::binary);
        const std::vector<char> bytes { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
        if (!input.good() && !input.eof()) {
            std::cerr << "fake hdc could not read the snapshot file back\n";
            return 65;
        }
        std::cout.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    std::cout << kInlineEndOutput << std::flush;
    return remove_device_path(root, *path);
}

int run_inline_screencap(const std::filesystem::path& root, std::string_view scenario, const std::string& command)
{
    const bool complete = command.find("cat '") != std::string::npos && command.find("__MAA_CAP_END__") != std::string::npos
                          && command.find("rm -f '") != std::string::npos && command.ends_with("; true");
    if (!complete) {
        std::cerr << "fake hdc received an incomplete inline screencap command\n";
        return 64;
    }
    const auto remote = inline_screencap_path(command);
    const auto path = remote ? map_device_path(root, *remote) : std::nullopt;
    if (!path || path->extension() != ".png") {
        std::cerr << "fake hdc could not parse the inline screencap command\n";
        return 64;
    }

    if (control_flag(root, "screencap-fail")) {
        std::cout << "[Fail]ScreenCap error\n";
        return remove_device_path(root, *path);
    }

    const cv::Size default_size = scenario == "pipeline" ? cv::Size(kPipelineWidth, kPipelineHeight) : cv::Size(10, 20);
    const cv::Size size = read_size_control(root, "snapshot-size").value_or(default_size);
    const bool decode_corrupt = scenario == "decode_failure" || control_flag(root, "decode-corrupt");
    const bool written = decode_corrupt ? write_bytes(*path, "not an image") : write_capture_image(*path, size, scenario);
    if (!written) {
        return 65;
    }

    std::cout << "ScreenCap saved to " << *remote << '\n';
    std::cout << kInlineScreencapBeginOutput;
    if (control_flag(root, "inline-cap-corrupt")) {
        std::cout << "corrupt payload";
    }
    else {
        std::ifstream input(*path, std::ios::binary);
        const std::vector<char> bytes { std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>() };
        if (!input.good() && !input.eof()) {
            std::cerr << "fake hdc could not read the screencap file back\n";
            return 65;
        }
        std::cout.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }
    std::cout << kInlineScreencapEndOutput << std::flush;
    return remove_device_path(root, *path);
}

int run_shell(const std::filesystem::path& root, std::string_view scenario, std::string_view serial, const std::string& command)
{
    if (command == "echo maa-ok") {
        if (scenario == "offline" || scenario == "tcp_tconn_failure_fast"
            || (scenario == "tcp_auto_tconn_recover" && !control_flag(root, "tconn-done"))) {
            std::cout << "error: offline\n";
            return 0;
        }
        if (scenario == "tcp_auto_tconn_recover" && control_flag(root, "probe-empty-once")) {
            // Model the hdc 3.2.0f quirk: the first shell after tconn succeeds
            // with empty stdout; the control unit must retry the probe once.
            std::error_code flag_error;
            std::filesystem::remove(root / "probe-empty-once", flag_error);
            return 0;
        }
        std::cout << "maa-ok\n" << std::flush;
        if (scenario == "connect_timeout") {
            // The public connect timeout is 20s, longer than this CTest. Model a
            // broken transport that reports success and closes stdout but refuses to exit.
            close_stdout();
            std::this_thread::sleep_for(2s);
        }
        return 0;
    }
    if (command == "cat") {
        if (scenario == "monitor_exit") {
            return 0;
        }
        // Report the monitor pid so the test can assert that releasing the
        // controller really terminates the child process.
        if (!write_bytes(root / "monitor.pid", std::to_string(current_process_id()))) {
            return 65;
        }
        if (scenario == "disconnect_monitor_exit_fail_fast") {
            // The mid-session disconnect test flips this control file to make the
            // monitor exit on demand; a reconnect removes it so the new monitor
            // stays alive.
            const auto deadline = std::chrono::steady_clock::now() + 30s;
            while (std::chrono::steady_clock::now() < deadline) {
                if (control_flag(root, "monitor-exit")) {
                    return 0;
                }
                std::this_thread::sleep_for(20ms);
            }
            return 0;
        }
        // The pipeline scenario runs many sequential tasks; keep the monitor
        // alive for the whole CTest budget even on slow Windows Debug CI.
        std::this_thread::sleep_for(scenario == "pipeline" ? 120s : 30s);
        return 0;
    }
    if (command == "param get const.product.model") {
        if (control_flag(root, "model-empty")) {
            return 0;
        }
        if (control_flag(root, "model-permission-denied")) {
            std::cout << "Permission denied\n";
            return 65;
        }
        if (control_flag(root, "model-timeout-alpha") && serial == "fake-alpha") {
            std::this_thread::sleep_for(5s);
            std::cout << "Late Model\n";
            return 0;
        }
        if (control_flag(root, "model-empty-once")) {
            std::error_code flag_error;
            std::filesystem::remove(root / "model-empty-once", flag_error);
            return 0;
        }
        if (control_flag(root, "uuid-disconnect")) {
            // Simulate the monitor dying while the model query is in flight: the
            // monitor exits (it polls monitor-exit) and the query itself reports
            // a failure after the link is already gone.
            if (!write_bytes(root / "monitor-exit", "1")) {
                return 65;
            }
            std::this_thread::sleep_for(150ms);
            std::cout << "[Fail]model unavailable\n";
            return 0;
        }
        std::cout << "Fake Model   \r\n";
        return 0;
    }
    if (command == "echo hello") {
        std::cout << "hello\n";
        return 0;
    }
    if (command == "badcmd") {
        std::cout << "/bin/sh: badcmd: not found\n";
        return 0;
    }
    if (command == "fake_nonzero") {
        std::cout << "transport failure\n";
        return 42;
    }
    if (command == "fake_block") {
        std::cout << "partial\n" << std::flush;
        std::this_thread::sleep_for(2s);
        std::cout << "late\n";
        return 0;
    }

    if (const auto remote = quoted_argument(command, "uitest dumpLayout -p '")) {
        if (control_flag(root, "dump-layout-fail")) {
            std::cout << "[Fail]Error opening file\n";
            return 0;
        }
        const auto path = map_device_path(root, *remote);
        const cv::Size default_size = scenario == "pipeline" ? cv::Size(kPipelineWidth, kPipelineHeight) : cv::Size(20, 40);
        const cv::Size size = read_size_control(root, "dump-layout-size").value_or(default_size);
        const std::string bounds = std::format(R"({{"attributes":{{"bounds":"[0,0][{},{}]"}},"children":[]}})", size.width, size.height);
        if (!path || !write_bytes(*path, bounds)) {
            return 65;
        }
        std::cout << "DumpLayout saved to:" << *remote << '\n';
        return 0;
    }
    if (command.find(kInlineMarker) != std::string::npos) {
        return run_inline_snapshot(root, scenario, command);
    }
    if (command.find(kInlineScreencapMarker) != std::string::npos) {
        return run_inline_screencap(root, scenario, command);
    }
    if (const auto remote = quoted_argument(command, "snapshot_display -f '")) {
        if (scenario == "fallback") {
            std::cout << "[Fail]snapshot unavailable\n";
            return 0;
        }
        const auto path = map_device_path(root, *remote);
        const cv::Size default_size = scenario == "pipeline" ? cv::Size(kPipelineWidth, kPipelineHeight) : cv::Size(10, 20);
        const cv::Size size = read_size_control(root, "snapshot-size").value_or(default_size);
        if (!path || path->extension() != ".jpeg" || !write_capture_image(*path, size, scenario)) {
            return 65;
        }
        std::cout << "success: snapshot display 0 width: 10, height: 20\n";
        return 0;
    }
    if (const auto remote = quoted_argument(command, "uitest screenCap -p '")) {
        const auto path = map_device_path(root, *remote);
        if (!path || path->extension() != ".png") {
            return 65;
        }
        if (control_flag(root, "screencap-fail")) {
            std::cout << "[Fail]ScreenCap error\n";
            return 0;
        }
        const cv::Size default_size = scenario == "pipeline" ? cv::Size(kPipelineWidth, kPipelineHeight) : cv::Size(10, 20);
        const cv::Size size = read_size_control(root, "snapshot-size").value_or(default_size);
        const bool decode_corrupt = scenario == "decode_failure" || control_flag(root, "decode-corrupt");
        const bool written = decode_corrupt ? write_bytes(*path, "not an image") : write_capture_image(*path, size, scenario);
        if (!written) {
            return 65;
        }
        std::cout << "ScreenCap saved to " << *remote << '\n';
        return 0;
    }
    if (command.starts_with("uitest uiInput ")) {
        std::cout << "No Error\n";
        return 0;
    }

    if (command == "bm dump -n 'com.example.app'") {
        std::cout
            << "bundle: " << kBundle << '\n'
            << R"({"wrapper":{"mainAbility":"com.example.app.MainAbility"},"errorCode":0,"description":"error and not found are valid JSON text"})"
            << '\n';
        return 0;
    }
    if (command.starts_with("aa start ")) {
        if (scenario == "activity_failure") {
            std::cout << "error: failed to start ability.\nError Code: 1\n";
            return 0;
        }
        if (scenario == "activity_recovery" && command == "aa start -a 'com.example.app.MainAbility' -b 'com.example.app'") {
            const auto counter_path = root / "aa-start-count";
            int count = 1;
            if (std::ifstream counter(counter_path); counter) {
                counter >> count;
                ++count;
            }
            if (!write_bytes(counter_path, std::to_string(count))) {
                return 65;
            }
            if (count == 2) {
                std::cout << "error: failed to start cached ability.\n";
                return 0;
            }
        }
        if (command == "aa start -a 'com.example.app.MainAbility' -b 'com.example.app'") {
            std::cout << "start ability successfully.\n";
            return 0;
        }
        return 64;
    }
    if (command.starts_with("aa force-stop ")) {
        if (scenario == "activity_failure") {
            std::cout << "error: failed to stop ability.\nError Code: 1\n";
            return 0;
        }
        if ((scenario == "activity" || scenario == "pipeline" || scenario == "disconnect_monitor_exit_fail_fast")
            && command == "aa force-stop 'com.example.app'") {
            std::cout << "force stop process successfully.\n";
            return 0;
        }
        return 64;
    }
    if (const auto remote = quoted_argument(command, "rm -f '")) {
        const auto path = map_device_path(root, *remote);
        if (!path) {
            return 64;
        }
        return remove_device_path(root, *path);
    }

    std::cerr << "fake hdc received an unknown shell command\n";
    return 64;
}

int tconn_target(const std::filesystem::path& root, std::string_view scenario, std::string_view serial)
{
    if (scenario == "tcp_auto_tconn_recover") {
        if (!write_bytes(root / "tconn-done", serial)) {
            return 65;
        }
        std::cout << "Connect OK\n";
        return 0;
    }
    if (scenario == "tcp_tconn_failure_fast") {
        std::cout << "[Fail]Connect failed\n";
        return 0;
    }
    std::cout << "Connect OK\n";
    return 0;
}

int fake_main(const std::vector<std::string>& argv)
{
    if (argv.size() == 3 && argv[1] == "--hold-stdout-ms") {
        const int hold_ms = std::clamp(std::atoi(argv[2].c_str()), 0, 30000);
        std::this_thread::sleep_for(std::chrono::milliseconds(hold_ms));
        return 0;
    }
#ifdef _WIN32
    if (_setmode(_fileno(stdout), _O_BINARY) == -1) {
        return 65;
    }
#endif
    const std::string scenario = environment("MAA_FAKE_HDC_SCENARIO");
    const auto root = MAA_NS::path(environment("MAA_FAKE_HDC_ROOT"));
    if (scenario.empty() || std::ranges::find(kScenarios, scenario) == kScenarios.end() || root.empty() || !root.is_absolute()
        || root.filename() != MAA_NS::path(scenario)) {
        std::cerr << "fake hdc requires a known scenario and its absolute sandbox\n";
        return 64;
    }

    std::error_code error;
    std::filesystem::create_directories(root / "device", error);
    if (error || !log_argv(root, argv)) {
        std::cerr << "fake hdc could not initialize its sandbox or argv log\n";
        return 65;
    }

    const std::vector<std::string> args(argv.begin() + 1, argv.end());
    if (args == std::vector<std::string> { "list", "targets" }) {
        return list_targets(root, scenario);
    }
    if (args.size() == 2 && args[0] == "tconn") {
        return tconn_target(root, scenario, args[1]);
    }
    if (args.size() < 3 || args[0] != "-t" || args[1].empty()) {
        std::cerr << "fake hdc requires -t and a nonempty serial\n";
        return 64;
    }

    const std::vector<std::string> command(args.begin() + 2, args.end());
    if (command.size() == 2 && command[0] == "shell") {
        return run_shell(root, scenario, args[1], command[1]);
    }
    return receive_file(root, scenario, command);
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> args;
    args.reserve(static_cast<size_t>(argc));
    for (int index = 0; index < argc; ++index) {
        args.emplace_back(MAA_NS::from_u16(argv[index]));
    }
    return fake_main(args);
}
#else
int main(int argc, char** argv)
{
    return fake_main(std::vector<std::string>(argv, argv + argc));
}
#endif
