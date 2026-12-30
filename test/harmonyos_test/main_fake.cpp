#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <MaaControlUnit/MaaControlUnitAPI.h>
#include <MaaFramework/MaaAPI.h>
#include <meojson/json.hpp>

#include "FakeHdcFixture.h"
#include "HostPathCheck.h"
#include "MaaUtils/Platform.h"
#include "TestUtils.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <unistd.h>
#endif

using namespace std::chrono_literals;
using harmonyos_test::Call;
using harmonyos_test::count_shell;
using harmonyos_test::Fixture;

namespace
{
constexpr std::string_view kSerial = "fake-device";
constexpr std::string_view kTcpSerial = "127.0.0.1:5555";
constexpr std::string_view kDeviceTempDir = "/data/local/tmp/";
constexpr std::string_view kInlineSnapshotMarker = "__MAA_SNAP_BEGIN__";
constexpr std::string_view kInlineScreencapMarker = "__MAA_CAP_BEGIN__";

std::string dump_call(const Call& call)
{
    json::array args;
    for (const auto& arg : call) {
        args.emplace_back(arg);
    }
    return json::value(args).dumps();
}

void print_calls(const std::vector<Call>& calls)
{
    for (const auto& call : calls) {
        std::cerr << "  " << dump_call(call) << '\n';
    }
}

class Unit
{
public:
    Unit(
        const Fixture& fixture,
        std::string serial = std::string(kSerial),
        MaaHarmonyOSScreencapMethod methods = MaaHarmonyOSScreencapMethod_Default,
        std::optional<std::filesystem::path> executable = std::nullopt)
    {
        const auto path = MAA_NS::path_to_utf8_string(executable ? *executable : fixture.fake());
        handle_ = MaaHarmonyOSControlUnitCreate(path.c_str(), serial.c_str(), methods, MaaHarmonyOSInputMethod_Default, "{}", "");
        HARMONYOS_CHECK(handle_ != nullptr);
    }

    ~Unit()
    {
        if (!handle_) {
            return;
        }
        std::ignore = handle_->inactive();
        MaaHarmonyOSControlUnitDestroy(handle_);
    }

    Unit(const Unit&) = delete;
    Unit& operator=(const Unit&) = delete;

    explicit operator bool() const { return handle_ != nullptr; }

    MaaHarmonyOSControlUnitHandle operator->() const { return handle_; }

private:
    MaaHarmonyOSControlUnitHandle handle_ = nullptr;
};

std::vector<std::string> shell_commands(const std::vector<Call>& calls, std::string_view prefix = { })
{
    std::vector<std::string> result;
    for (const auto& call : calls) {
        if (call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3].starts_with(prefix)) {
            result.emplace_back(call[3]);
        }
    }
    return result;
}

cv::Size capture_size(Unit& unit)
{
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty());
    return image.empty() ? cv::Size { } : image.size();
}

bool process_alive(long long pid)
{
    if (pid <= 0) {
        return false;
    }
#ifdef _WIN32
    HANDLE handle = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return false;
    }
    DWORD exit_code = 0;
    const bool alive = ::GetExitCodeProcess(handle, &exit_code) != 0 && exit_code == STILL_ACTIVE;
    ::CloseHandle(handle);
    return alive;
#else
    if (::kill(static_cast<pid_t>(pid), 0) == 0) {
        return true;
    }
    return errno == EPERM;
#endif
}

bool wait_for_process_exit(long long pid, std::chrono::milliseconds timeout = 2s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (!process_alive(pid)) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return !process_alive(pid);
}

long long current_process_id()
{
#ifdef _WIN32
    return static_cast<long long>(_getpid());
#else
    return static_cast<long long>(::getpid());
#endif
}

size_t temp_file_count_in(const std::filesystem::path& directory)
{
    const std::string prefix = "maa_hdc_" + std::to_string(current_process_id()) + "_";
    size_t count = 0;
    try {
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            if (MAA_NS::path_to_utf8_string(entry.path().filename()).starts_with(prefix)) {
                ++count;
            }
        }
    }
    catch (const std::filesystem::filesystem_error&) {
        HARMONYOS_CHECK(false);
    }
    return count;
}

// Counts this process's leftover `maa_hdc_<pid>_*` host temporary files: the
// control unit must remove them even when the device-side rm had to be retried.
size_t host_temp_file_count()
{
    std::error_code error;
    const auto directory = std::filesystem::temp_directory_path(error);
    if (error || directory.empty()) {
        HARMONYOS_CHECK(false);
        return 0;
    }
    return temp_file_count_in(directory);
}

bool connect_unit(const Fixture& fixture, Unit& unit, size_t monitor_count = 1)
{
    const bool connected = unit->connect();
    HARMONYOS_CHECK(connected);
    HARMONYOS_CHECK(unit->connected());
    if (connected) {
        HARMONYOS_CHECK(fixture.wait_for_monitor_count(monitor_count));
    }
    return connected;
}

void check_calls(const std::vector<Call>& actual, const std::vector<Call>& expected)
{
    if (actual == expected) {
        return;
    }
    HARMONYOS_CHECK(false);
    std::cerr << "expected calls:\n";
    print_calls(expected);
    std::cerr << "actual calls:\n";
    print_calls(actual);
}

void check_construction_info(
    const Unit& unit,
    std::string_view hdc_serial,
    MaaHarmonyOSScreencapMethod methods = MaaHarmonyOSScreencapMethod_Default)
{
    const auto info = unit->get_info();
    HARMONYOS_CHECK(info.contains("type") && info.at("type").as_string() == "harmonyos");
    HARMONYOS_CHECK(info.contains("hdc_path") && info.at("hdc_path").is_string());
    HARMONYOS_CHECK(info.contains("hdc_serial") && info.at("hdc_serial").as_string() == hdc_serial);
    HARMONYOS_CHECK(info.contains("screencap_methods") && info.at("screencap_methods").as_integer() == static_cast<int64_t>(methods));
    HARMONYOS_CHECK(
        info.contains("input_methods") && info.at("input_methods").as_integer() == static_cast<int64_t>(MaaHarmonyOSInputMethod_Default));
    HARMONYOS_CHECK(info.contains("agent_path") && info.at("agent_path").is_string());
    HARMONYOS_CHECK(info.contains("config") && info.at("config").is_object());
    // Runtime state is exposed through dedicated interfaces only.
    HARMONYOS_CHECK(!info.contains("effective_serial"));
    HARMONYOS_CHECK(!info.contains("connected"));
    HARMONYOS_CHECK(!info.contains("screencap_method"));
    HARMONYOS_CHECK(!info.contains("physical_size"));
}

std::vector<std::string> capture_remotes(const std::vector<Call>& calls, std::string_view operation, std::string_view extension)
{
    const std::string prefix = std::string(operation) + "'";
    const std::string suffix = std::string(extension) + "'";
    std::vector<std::string> result;
    for (const auto& command : shell_commands(calls, operation)) {
        // Skip the single-command inline form; it also starts with the capture
        // prefix but is not a standalone `snapshot_display -f '<path>'` call.
        if (command.find(kInlineSnapshotMarker) != std::string::npos || command.find(kInlineScreencapMarker) != std::string::npos) {
            continue;
        }
        if (!command.starts_with(prefix) || !command.ends_with(suffix) || command.size() <= prefix.size() + suffix.size()) {
            continue;
        }
        result.emplace_back(command.substr(prefix.size(), command.size() - prefix.size() - 1));
    }
    return result;
}

std::optional<std::string> unique_remote(const std::vector<Call>& calls, std::string_view operation, std::string_view extension)
{
    const auto remotes = capture_remotes(calls, operation, extension);
    HARMONYOS_CHECK(remotes.size() == 1);
    if (remotes.size() != 1 || !remotes.front().starts_with(kDeviceTempDir)) {
        HARMONYOS_CHECK(false);
        return std::nullopt;
    }
    return remotes.front();
}

size_t count_inline_snapshot(const std::vector<Call>& calls)
{
    return static_cast<size_t>(std::ranges::count_if(shell_commands(calls), [](const std::string& command) {
        return command.find(kInlineSnapshotMarker) != std::string::npos;
    }));
}

size_t count_inline_screencap(const std::vector<Call>& calls)
{
    return static_cast<size_t>(std::ranges::count_if(shell_commands(calls), [](const std::string& command) {
        return command.find(kInlineScreencapMarker) != std::string::npos;
    }));
}

size_t count_tconn(const std::vector<Call>& calls)
{
    return static_cast<size_t>(std::ranges::count_if(calls, [](const Call& call) { return call.size() == 2 && call[0] == "tconn"; }));
}

size_t count_standalone_capture_commands(const std::vector<Call>& calls, std::string_view operation)
{
    size_t count = 0;
    for (const auto& command : shell_commands(calls, operation)) {
        if (command.find(kInlineSnapshotMarker) != std::string::npos || command.find(kInlineScreencapMarker) != std::string::npos) {
            continue;
        }
        ++count;
    }
    return count;
}

size_t count_file_recv(const std::vector<Call>& calls, std::string_view remote = { })
{
    return static_cast<size_t>(std::ranges::count_if(calls, [&](const Call& call) {
        return call.size() == 6 && call[0] == "-t" && call[2] == "file" && call[3] == "recv" && (remote.empty() || call[4] == remote);
    }));
}

size_t count_capture_file_recv(const std::vector<Call>& calls, std::string_view extension)
{
    return static_cast<size_t>(std::ranges::count_if(calls, [&](const Call& call) {
        return call.size() == 6 && call[0] == "-t" && call[2] == "file" && call[3] == "recv" && call[4].ends_with(extension);
    }));
}

size_t device_file_count(const Fixture& fixture)
{
    std::error_code error;
    size_t count = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(fixture.device(), error)) {
        ++count;
    }
    HARMONYOS_CHECK(!error);
    return count;
}

void check_transfer_cleanup(const Fixture& fixture, const std::vector<Call>& calls, const std::string& remote)
{
    size_t receive_count = 0;
    std::string raw_host;
    std::filesystem::path host;
    for (const auto& call : calls) {
        if (call.size() == 6 && call[0] == "-t" && call[2] == "file" && call[3] == "recv" && call[4] == remote) {
            ++receive_count;
            raw_host = call[5];
            host = MAA_NS::path(call[5]);
        }
    }
    const size_t remove_count = count_shell(calls, "rm -f '" + remote + "'");
    if (receive_count != 1 || remove_count < 1) {
        std::cerr << "transfer mismatch for remote: " << remote << "; receive_count=" << receive_count << ", remove_count=" << remove_count
                  << "\nactual calls:\n";
        print_calls(calls);
    }
    HARMONYOS_CHECK(receive_count == 1);
    HARMONYOS_CHECK(remove_count >= 1);
    if (receive_count == 1) {
        HARMONYOS_CHECK(harmonyos_test::is_native_absolute_host_path(raw_host));
        HARMONYOS_CHECK(host.is_absolute());
        HARMONYOS_CHECK(host.filename() == MAA_NS::path(remote).filename());
        std::error_code error;
        HARMONYOS_CHECK(!std::filesystem::exists(host, error) && !error);
    }
    std::error_code error;
    HARMONYOS_CHECK(!std::filesystem::exists(fixture.device() / MAA_NS::path(remote).filename(), error) && !error);
}

void test_connect(Fixture& fixture)
{
    std::optional<long long> monitor_pid;
    {
        Unit unit(fixture);
        if (!unit || !connect_unit(fixture, unit)) {
            return;
        }

        std::string uuid;
        HARMONYOS_CHECK(unit->request_uuid(uuid));
        HARMONYOS_CHECK(uuid == "Fake Model@fake-device");
        check_construction_info(unit, kSerial);

        std::vector<std::string> devices;
        HARMONYOS_CHECK(unit->find_device(devices));
        HARMONYOS_CHECK(devices == std::vector<std::string> { "fake-device" });

        HARMONYOS_CHECK(fixture.wait_for_monitor_pid(2s).has_value());
        const size_t dump_layout_after_connect = fixture.dump_layout_count();
        HARMONYOS_CHECK(dump_layout_after_connect == 1);

        // P1: inactive() only cleans leftover temporary files. The monitor and
        // the physical-size cache must survive repeated calls.
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
        check_construction_info(unit, kSerial);
        HARMONYOS_CHECK(fixture.device_is_empty());

        cv::Mat image(1, 1, CV_8UC3);
        HARMONYOS_CHECK(unit->screencap(image));
        HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
        HARMONYOS_CHECK(fixture.dump_layout_count() == dump_layout_after_connect);
#ifdef _WIN32
        // Gate T19-A: the Windows file-recv slot stays registered until cleanup.
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
#else
        HARMONYOS_CHECK(fixture.device_is_empty());
#endif

        // P1: a failed device-side removal leaves the temporary file registered,
        // and the next inactive() must retry the cleanup. Without this the test
        // would only ever see an already-empty device directory.
#ifndef _WIN32
        fixture.write_control_flag("rm-fail-once");
#endif
        cv::Mat second(1, 1, CV_8UC3);
        HARMONYOS_CHECK(unit->screencap(second));
        HARMONYOS_CHECK(!second.empty() && second.cols == 20 && second.rows == 40);
        HARMONYOS_CHECK(!fixture.device_is_empty());
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
        HARMONYOS_CHECK(fixture.device_is_empty());

        // P1: an explicit reconnect replaces the old monitor instead of
        // reusing it, and the session state is rebuilt.
        const auto old_pid = fixture.read_monitor_pid();
        HARMONYOS_CHECK(old_pid.has_value());
        HARMONYOS_CHECK(unit->connect());
        HARMONYOS_CHECK(unit->connected());
        HARMONYOS_CHECK(fixture.wait_for_monitor_count(2));
        monitor_pid = fixture.wait_for_monitor_pid(2s, old_pid);
        HARMONYOS_CHECK(monitor_pid.has_value());
        HARMONYOS_CHECK(monitor_pid && old_pid && *monitor_pid != *old_pid);

        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
    }

    // P1: the session is released on destruction, so the monitor process exits.
    HARMONYOS_CHECK(monitor_pid.has_value());
    if (monitor_pid) {
        HARMONYOS_CHECK(wait_for_process_exit(*monitor_pid));
    }
}

bool log_contains_unconnected_error(const std::filesystem::path& log_file)
{
    std::ifstream input(log_file);
    HARMONYOS_CHECK(input.is_open());
    if (!input.is_open()) {
        return false;
    }
    std::string line;
    while (std::getline(input, line)) {
        if (line.find("[ERR]") != std::string::npos && line.find("HarmonyOS device is not connected") != std::string::npos) {
            return true;
        }
    }
    return false;
}

void test_connect_none_method(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_None);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    HARMONYOS_CHECK(fixture.dump_layout_count() == 0);
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());

    cv::Mat image;
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(image.empty());
    HARMONYOS_CHECK(fixture.dump_layout_count() == 0);

    std::string uuid;
    HARMONYOS_CHECK(unit->request_uuid(uuid));
    HARMONYOS_CHECK(uuid == "Fake Model@fake-device");
    HARMONYOS_CHECK(unit->click(1, 2));
    HARMONYOS_CHECK(count_shell(fixture.calls(), "uitest uiInput click 1 2") == 1);

    // An explicit reconnect keeps the same guarantee.
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(fixture.wait_for_monitor_count(2));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());
}

void test_connect_log_clean(Fixture& fixture)
{
    const auto logs = fixture.root() / "logs";
    std::error_code error;
    std::filesystem::create_directories(logs, error);
    HARMONYOS_CHECK(!error);
    if (error) {
        return;
    }
    const std::string log_dir = MAA_NS::path_to_utf8_string(logs);
    HARMONYOS_CHECK(
        MaaGlobalSetOption(MaaGlobalOption_LogDir, const_cast<char*>(log_dir.c_str()), static_cast<MaaOptionValueSize>(log_dir.size())));

    const std::string hdc_path = MAA_NS::path_to_utf8_string(fixture.fake());
    auto* controller = MaaHarmonyOSControllerCreate(
        hdc_path.c_str(),
        std::string(kSerial).c_str(),
        MaaHarmonyOSScreencapMethod_Default,
        MaaHarmonyOSInputMethod_Default,
        "{}",
        "");
    HARMONYOS_CHECK(controller != nullptr);
    if (!controller) {
        return;
    }

    const auto connection = MaaControllerPostConnection(controller);
    HARMONYOS_CHECK(MaaControllerWait(controller, connection) == MaaStatus_Succeeded);
    HARMONYOS_CHECK(MaaControllerConnected(controller));

    auto* uuid_buffer = MaaStringBufferCreate();
    HARMONYOS_CHECK(uuid_buffer != nullptr);
    if (uuid_buffer) {
        HARMONYOS_CHECK(MaaControllerGetUuid(controller, uuid_buffer));
        HARMONYOS_CHECK(std::string_view(MaaStringBufferGet(uuid_buffer)) == "Fake Model@fake-device");
        MaaStringBufferDestroy(uuid_buffer);
    }

    MaaControllerDestroy(controller);

    const auto log_file = logs / "maafw.log";
    const auto file_size = std::filesystem::file_size(log_file, error);
    HARMONYOS_CHECK(!error && file_size > 0);
    // ControllerAgent calls get_uuid() before dispatching connect; that
    // pre-connect probe must not emit a spurious [ERR] log line.
    HARMONYOS_CHECK(!log_contains_unconnected_error(log_file));

    Unit unconnected(fixture);
    if (!unconnected) {
        return;
    }
    std::string uuid = "unchanged";
    HARMONYOS_CHECK(!unconnected->request_uuid(uuid));
    HARMONYOS_CHECK(uuid == "unchanged");
    HARMONYOS_CHECK(!log_contains_unconnected_error(log_file));

    // Operational commands on an unconnected unit must still log [ERR].
    std::string output;
    HARMONYOS_CHECK(!unconnected->shell("echo test", output, 1s));
    HARMONYOS_CHECK(log_contains_unconnected_error(log_file));
}

void test_auto_single(Fixture& fixture)
{
    Unit unit(fixture, "");
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    check_construction_info(unit, "");
    std::string uuid;
    HARMONYOS_CHECK(unit->request_uuid(uuid));
    HARMONYOS_CHECK(uuid == "Fake Model@fake-auto");
    for (const auto& call : fixture.calls()) {
        if (call == Call { "list", "targets" }) {
            continue;
        }
        HARMONYOS_CHECK(call.size() >= 2 && call[0] == "-t" && call[1] == "fake-auto");
    }
}

void test_auto_rejected(Fixture& fixture)
{
    Unit unit(fixture, "");
    if (!unit) {
        return;
    }
    HARMONYOS_CHECK(!unit->connect());
    HARMONYOS_CHECK(!unit->connected());
    check_calls(fixture.calls(), { { "list", "targets" } });
}

void test_offline(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    HARMONYOS_CHECK(!unit->connect());
    HARMONYOS_CHECK(!unit->connected());
    check_calls(fixture.calls(), { { "-t", "fake-device", "shell", "echo maa-ok" } });
}

void test_connect_timeout(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    HARMONYOS_CHECK(!unit->connect());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    HARMONYOS_CHECK(elapsed < 1500ms);
    HARMONYOS_CHECK(!unit->connected());
    HARMONYOS_CHECK(fixture.monitor_count() == 0);
}

void test_monitor_exit(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    const bool connected = unit->connect();
    if (connected) {
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        while (unit->connected() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
    }
    HARMONYOS_CHECK(!unit->connected());
    HARMONYOS_CHECK(fixture.wait_for_monitor_count(1));
}

void test_disconnect_monitor_exit_fail_fast(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    const auto first_monitor = fixture.wait_for_monitor_pid(2s);
    HARMONYOS_CHECK(first_monitor.has_value());

    // Leave one device-side temporary file registered before the link dies: the
    // one-shot rm failure stands in for an rm that could not run while
    // disconnected, so only the reconnect cleanup can remove it.
#ifndef _WIN32
    fixture.write_control_flag("rm-fail-once");
#endif
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(20, 40));
    HARMONYOS_CHECK(!fixture.device_is_empty());

    // Populate the ability cache before the link dies: a reconnect clears it, so
    // the first start afterwards must resolve the ability again.
    HARMONYOS_CHECK(unit->start_app("com.example.app"));

    // Make the fake `hdc shell cat` monitor exit, as if the link died
    // mid-session: the controller lives on, only the monitor process goes away.
    fixture.write_control_flag("monitor-exit");
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (unit->connected() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(10ms);
    }
    HARMONYOS_CHECK(!unit->connected());
    if (first_monitor) {
        HARMONYOS_CHECK(wait_for_process_exit(*first_monitor));
    }

    // Every session operation must fail fast without spawning another hdc
    // process: a dead monitor must not produce a fake success from a fresh hdc.
    const size_t calls_before = fixture.calls().size();
    cv::Mat image;
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(!unit->click(2, 2));
    HARMONYOS_CHECK(!unit->swipe(1, 2, 3, 4, 200));
    HARMONYOS_CHECK(!unit->click_key(4));
    HARMONYOS_CHECK(!unit->input_text("offline"));
    HARMONYOS_CHECK(!unit->start_app("com.example.app"));
    HARMONYOS_CHECK(!unit->stop_app("com.example.app"));
    std::string shell_output;
    HARMONYOS_CHECK(!unit->shell("echo offline", shell_output, 1s));
    std::string uuid;
    HARMONYOS_CHECK(!unit->request_uuid(uuid));
    HARMONYOS_CHECK(uuid.empty());
    HARMONYOS_CHECK(fixture.calls().size() == calls_before);

    // Enumerating host-visible targets does not depend on a live session, so it
    // must keep working while the monitor is gone.
    std::vector<std::string> devices;
    HARMONYOS_CHECK(unit->find_device(devices));
    HARMONYOS_CHECK(devices == std::vector<std::string>({ "fake-device" }));
    HARMONYOS_CHECK(fixture.calls().size() == calls_before + 1);

    // Reconnect: the control file is gone, so the new monitor stays alive, and
    // connect() must retry the leftover device temporary file immediately,
    // before the first new capture.
    fixture.remove_control("monitor-exit");
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(fixture.device_is_empty());
    if (first_monitor) {
        HARMONYOS_CHECK(fixture.wait_for_monitor_pid(2s, *first_monitor).has_value());
    }
    HARMONYOS_CHECK(fixture.wait_for_monitor_count(2));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(20, 40));
    HARMONYOS_CHECK(unit->click(2, 2));

    // The monitor can also die while the model query is in flight: the query
    // reports failure after the monitor is gone, and request_uuid() must return
    // false instead of degrading to the bare serial.
    fixture.write_control_flag("uuid-disconnect");
    std::string mid_query_uuid;
    HARMONYOS_CHECK(!unit->request_uuid(mid_query_uuid));
    HARMONYOS_CHECK(mid_query_uuid.empty());
    const auto race_deadline = std::chrono::steady_clock::now() + 2s;
    while (unit->connected() && std::chrono::steady_clock::now() < race_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    HARMONYOS_CHECK(!unit->connected());

    // Final reconnect restores every operation.
    fixture.remove_control("uuid-disconnect");
    fixture.remove_control("monitor-exit");
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(fixture.wait_for_monitor_count(3));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(20, 40));
    HARMONYOS_CHECK(unit->request_uuid(uuid) && uuid == "Fake Model@fake-device");

    const std::string dump_command = "bm dump -n 'com.example.app'";
    const size_t dumps_before = count_shell(fixture.calls(), dump_command);
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(count_shell(fixture.calls(), dump_command) == dumps_before + 1);
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(count_shell(fixture.calls(), dump_command) == dumps_before + 1);
    HARMONYOS_CHECK(unit->stop_app("com.example.app"));

    // Both platforms must leave no leftovers once the session cleans up.
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_find_device(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    std::vector<std::string> devices;
    HARMONYOS_CHECK(unit->find_device(devices));
    HARMONYOS_CHECK(devices == std::vector<std::string>({ "fake-alpha", "fake-beta" }));
    check_calls(fixture.calls(), { { "list", "targets" } });
}

void test_find_device_failure(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    std::vector<std::string> devices { "unchanged" };
    HARMONYOS_CHECK(!unit->find_device(devices));
    HARMONYOS_CHECK(devices == std::vector<std::string> { "unchanged" });
}

void test_find_device_exit_empty(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    std::vector<std::string> devices { "unchanged" };
    HARMONYOS_CHECK(!unit->find_device(devices));
    HARMONYOS_CHECK(devices == std::vector<std::string> { "unchanged" });
}

void test_find_device_help_output(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit) {
        return;
    }
    std::vector<std::string> devices { "unchanged" };
    HARMONYOS_CHECK(!unit->find_device(devices));
    HARMONYOS_CHECK(devices == std::vector<std::string> { "unchanged" });
}

void test_capture(Fixture& fixture, bool snapshot)
{
    const auto method = snapshot ? MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv : MaaHarmonyOSScreencapMethod_ScreenCap;
    Unit unit(fixture, std::string(kSerial), method);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40 && image.type() == CV_8UC3);
    check_construction_info(unit, kSerial, method);

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(shell_commands(calls, snapshot ? "uitest screenCap -p " : "snapshot_display -f ").empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);

#ifdef _WIN32
    // Gate T19-A: Windows never streams inline, so even a snapshot-only unit
    // reuses a file-recv slot. The frame itself must not spawn a standalone rm;
    // inactive() is what drops the slot.
    const bool via_recv = true;
#else
    const bool via_recv = false;
#endif
    if (via_recv) {
        const auto remote = unique_remote(calls, snapshot ? "snapshot_display -f " : "uitest screenCap -p ", snapshot ? ".jpeg" : ".png");
        HARMONYOS_CHECK(count_inline_snapshot(calls) == 0);
        if (remote) {
            HARMONYOS_CHECK(count_file_recv(calls, *remote) == 1);
            HARMONYOS_CHECK(count_shell(calls, "rm -f '" + *remote + "'") == 0);
            HARMONYOS_CHECK(!fixture.device_is_empty());
        }
        HARMONYOS_CHECK(unit->inactive());
        const auto after = fixture.calls();
        if (remote) {
            check_transfer_cleanup(fixture, after, *remote);
        }
        HARMONYOS_CHECK(fixture.device_is_empty());
        HARMONYOS_CHECK(host_temp_file_count() == 0);
        return;
    }

    // POSIX inline path: one shell command, no file recv, and the command's own
    // `; rm -f` keeps the device clean during the session.
    if (snapshot) {
        HARMONYOS_CHECK(count_inline_snapshot(calls) == 1);
        HARMONYOS_CHECK(count_inline_screencap(calls) == 0);
    }
    else {
        HARMONYOS_CHECK(count_inline_screencap(calls) == 1);
        HARMONYOS_CHECK(count_inline_snapshot(calls) == 0);
    }
    HARMONYOS_CHECK(count_capture_file_recv(calls, snapshot ? ".jpeg" : ".png") == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
}

void test_fallback(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(image.cols == 20 && image.rows == 40);
    check_construction_info(unit, kSerial);

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(host_temp_file_count() == 0);
#ifdef _WIN32
    // Gate T19-A: without the inline path the failed snapshot attempt itself is
    // the standalone `snapshot_display -f` command (exactly one), and the
    // fallback must not retry it a second time for the same frame.
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "snapshot_display -f ") == 1);
#else
    // snapshot_display itself reported failure: neither the inline path nor the
    // file-recv retry may run a standalone snapshot command (that would waste a
    // second ~500 ms failure for the same frame).
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "snapshot_display -f ") == 0);
#endif

#ifdef _WIN32
    const auto captured = unique_remote(calls, "uitest screenCap -p ", ".png");
    HARMONYOS_CHECK(captured.has_value());
    if (captured) {
        HARMONYOS_CHECK(count_file_recv(calls, *captured) == 1);
        HARMONYOS_CHECK(count_shell(calls, "rm -f '" + *captured + "'") == 0);
        HARMONYOS_CHECK(!fixture.device_is_empty());
    }
    HARMONYOS_CHECK(unit->inactive());
    const auto after = fixture.calls();
    if (captured) {
        check_transfer_cleanup(fixture, after, *captured);
    }
    HARMONYOS_CHECK(fixture.device_is_empty());
#else
    // The ScreenCap fallback now uses its own inline fast path: one snapshot
    // inline attempt that reported a tool failure, then one inline ScreenCap
    // command with no file recv.
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 1);
    HARMONYOS_CHECK(count_inline_screencap(calls) == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
#endif
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_geometry_aspect_change(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1080, 2400));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // Foldable unfolds into another portrait geometry after connect().
    fixture.write_size_control("dump-layout-size", cv::Size(1800, 2000));
    fixture.write_size_control("snapshot-size", cv::Size(1800, 2000));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);
}

void test_geometry_runtime_resolution(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    fixture.write_size_control("snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));

    // Same aspect ratio resolution switch while the session is running.
    fixture.write_size_control("dump-layout-size", cv::Size(752, 1629));
    fixture.write_size_control("snapshot-size", cv::Size(752, 1629));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);
}

void test_geometry_smart_resolution(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    fixture.write_size_control("snapshot-size", cv::Size(720, 1560));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    for (int frame = 0; frame < 3; ++frame) {
        HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    }
    // Smart-resolution scaling must not trigger any extra dumpLayout.
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);
}

void test_geometry_transient_failure(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    fixture.write_size_control("snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    fixture.write_size_control("dump-layout-size", cv::Size(752, 1629));
    fixture.write_size_control("snapshot-size", cv::Size(752, 1629));
    fixture.write_control_flag("dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    // The first retry happens on the very next frame, so a transient failure
    // during the geometry change self-heals immediately.
    fixture.remove_control("dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);
}

void test_geometry_stale_layout_transition(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1080, 2400));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // Foldable unfolds to 1800x2000 while dumpLayout still reports the old
    // portrait geometry during the transition animation.
    fixture.write_size_control("snapshot-size", cv::Size(1800, 2000));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    // The next frame sees the updated bounds and recovers on the immediate retry.
    fixture.write_size_control("dump-layout-size", cv::Size(1800, 2000));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);
}

void test_geometry_orientation_flip(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // The device rotates to landscape while dumpLayout still reports the
    // portrait layout during the rotation animation.
    fixture.write_size_control("snapshot-size", cv::Size(2444, 1128));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(2444, 1128));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    // The next frame sees the landscape layout and refreshes without stretching.
    fixture.write_size_control("dump-layout-size", cv::Size(2444, 1128));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(2444, 1128));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(2444, 1128));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);
}

void test_geometry_persistent_failure(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1080, 2400));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // The device unfolds to 1800x2000 while dumpLayout keeps failing.
    fixture.write_size_control("snapshot-size", cv::Size(1800, 2000));
    fixture.write_control_flag("dump-layout-fail");
    for (int frame = 0; frame < 10; ++frame) {
        // A stale physical size must never force a non-uniform stretch.
        HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    }
    // Exponential backoff: retries on frames 1, 2, 4 and 8 only.
    HARMONYOS_CHECK(fixture.dump_layout_count() == 5);
}

void test_geometry_late_physical_size(Fixture& fixture)
{
    fixture.write_control_flag("dump-layout-fail");
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    fixture.write_size_control("snapshot-size", cv::Size(720, 1560));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // No physical size is known yet, so the raw frame is returned as-is.
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(720, 1560));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    fixture.remove_control("dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);
}

void test_geometry_same_aspect_stale_transition(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    fixture.write_size_control("snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // Same orientation and aspect ratio, so only the raw size reveals the
    // switch; the first dumpLayout still reports the previous bounds. Locking
    // the new raw size here would freeze the stale geometry forever.
    fixture.write_size_control("snapshot-size", cv::Size(752, 1629));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 2);

    // The transition ends: the single recheck sees the new bounds and the
    // output switches to them.
    fixture.write_size_control("dump-layout-size", cv::Size(752, 1629));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);

    // A failed dumpLayout during the recheck is not a verdict: the next
    // successful old-bounds result must be rechecked again instead of being
    // confirmed one frame too early (which would freeze the stale bounds).
    fixture.write_size_control("snapshot-size", cv::Size(564, 1222));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 4);

    fixture.write_control_flag("dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 5);

    fixture.remove_control("dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 6);

    fixture.write_size_control("dump-layout-size", cv::Size(564, 1222));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(564, 1222));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 7);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(564, 1222));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 7);
}

void test_geometry_runtime_smart_resolution_toggle(Fixture& fixture)
{
    fixture.write_size_control("dump-layout-size", cv::Size(1128, 2444));
    fixture.write_size_control("snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    // Smart resolution is enabled while the session is running: the raw frame
    // shrinks but the physical bounds keep the original geometry. Two
    // dumpLayouts confirm the change, then steady state costs none.
    fixture.write_size_control("snapshot-size", cv::Size(720, 1560));
    for (int frame = 0; frame < 4; ++frame) {
        HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    }
    HARMONYOS_CHECK(fixture.dump_layout_count() == 3);
}

void test_capture_failure(Fixture& fixture, bool decode)
{
    const auto method = decode ? MaaHarmonyOSScreencapMethod_ScreenCap : MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv;
    Unit unit(fixture, std::string(kSerial), method);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    cv::Mat image(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 1 && image.rows == 1);

    const auto calls = fixture.calls();
    const auto remote = unique_remote(calls, decode ? "uitest screenCap -p " : "snapshot_display -f ", decode ? ".png" : ".jpeg");
    if (remote) {
        check_transfer_cleanup(fixture, calls, *remote);
    }
    HARMONYOS_CHECK(fixture.device_is_empty());
}

void test_screencap_inline_success(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
    HARMONYOS_CHECK(fixture.dump_layout_count() == 1);

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(host_temp_file_count() == 0);
#ifdef _WIN32
    // Gate T19-A: Windows never streams inline and reuses the file-recv slot.
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 0);
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "snapshot_display -f ") == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 1);
    HARMONYOS_CHECK(device_file_count(fixture) == 1);
#else
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 1);
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "snapshot_display -f ") == 0);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());
#endif
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_screencap_inline_corrupt_fallback_and_trip(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

#ifdef _WIN32
    // Gate T19-A disables inline streaming on Windows, so there is nothing to
    // trip; the slot path must still behave and recover across a reconnect.
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(count_inline_snapshot(fixture.calls()) == 0);
    HARMONYOS_CHECK(count_capture_file_recv(fixture.calls(), ".jpeg") == 2);
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    return;
#else
    fixture.write_control_flag("inline-corrupt");
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);

    auto calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 1);
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "snapshot_display -f ") == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 1);
    HARMONYOS_CHECK(host_temp_file_count() == 0);

    // The fast path stays tripped for the rest of this session: the next frame
    // must go straight to file recv without another single-command attempt.
    fixture.remove_control("inline-corrupt");
    HARMONYOS_CHECK(unit->screencap(image));
    calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 2);

    // An explicit reconnect rebuilds the session state and re-enables the fast path.
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(unit->screencap(image));
    calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 2);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 2);
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
#endif
}

void test_screencap_inline_transient_both_fail_no_trip(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

#ifdef _WIN32
    fixture.write_control_flag("recv-fail-once");
    cv::Mat image(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
#else
    // Both capture paths fail once in the same frame: this is a transient device
    // fault, not a verdict, so the session must keep the inline fast path.
    fixture.write_control_flag("inline-corrupt");
    fixture.write_control_flag("recv-fail-once");
    cv::Mat image(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    auto calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 1);
    HARMONYOS_CHECK(fixture.device_is_empty());

    // The transient corruption is gone; only a false trip would keep the fast
    // path disabled now.
    fixture.remove_control("inline-corrupt");
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
    calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_snapshot(calls) == 2);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".jpeg") == 1);
#endif
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_screencap_png_inline_success(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
    HARMONYOS_CHECK(host_temp_file_count() == 0);

    const auto calls = fixture.calls();
#ifdef _WIN32
    HARMONYOS_CHECK(count_inline_screencap(calls) == 0);
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "uitest screenCap -p ") == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 1);
    HARMONYOS_CHECK(device_file_count(fixture) == 1);
#else
    HARMONYOS_CHECK(count_inline_screencap(calls) == 1);
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "uitest screenCap -p ") == 0);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());
#endif

    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_screencap_png_inline_corrupt_fallback_and_trip(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

#ifdef _WIN32
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(count_inline_screencap(fixture.calls()) == 0);
    HARMONYOS_CHECK(count_capture_file_recv(fixture.calls(), ".png") == 2);
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    return;
#else
    fixture.write_control_flag("inline-cap-corrupt");
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);

    auto calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_screencap(calls) == 1);
    HARMONYOS_CHECK(count_standalone_capture_commands(calls, "uitest screenCap -p ") == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 1);
    HARMONYOS_CHECK(host_temp_file_count() == 0);

    // The fast path stays tripped for the rest of this session.
    fixture.remove_control("inline-cap-corrupt");
    HARMONYOS_CHECK(unit->screencap(image));
    calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_screencap(calls) == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 2);

    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(unit->screencap(image));
    calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_screencap(calls) == 2);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 2);
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
#endif
}

void test_screencap_png_inline_transient_both_fail_no_trip(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

#ifdef _WIN32
    fixture.write_control_flag("recv-fail-once");
    cv::Mat image(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
#else
    fixture.write_control_flag("inline-cap-corrupt");
    fixture.write_control_flag("recv-fail-once");
    cv::Mat image(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(image));
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    auto calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_screencap(calls) == 1);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 1);
    HARMONYOS_CHECK(fixture.device_is_empty());

    fixture.remove_control("inline-cap-corrupt");
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
    calls = fixture.calls();
    HARMONYOS_CHECK(count_inline_screencap(calls) == 2);
    HARMONYOS_CHECK(count_capture_file_recv(calls, ".png") == 1);
#endif
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_tcp_auto_tconn_recover(Fixture& fixture)
{
    fixture.write_control_flag("probe-empty-once");
    Unit unit(fixture, std::string(kTcpSerial));
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    auto calls = fixture.calls();
    HARMONYOS_CHECK(count_tconn(calls) == 1);
    HARMONYOS_CHECK(std::ranges::any_of(calls, [](const Call& call) { return call == Call { "tconn", std::string(kTcpSerial) }; }));
    // Initial failure, one empty post-tconn probe, then the bounded retry.
    HARMONYOS_CHECK(count_shell(calls, "echo maa-ok") == 3);
    HARMONYOS_CHECK(unit->connected());

    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(fixture.wait_for_monitor_count(2));

    calls = fixture.calls();
    HARMONYOS_CHECK(count_tconn(calls) == 1);
    HARMONYOS_CHECK(count_shell(calls, "echo maa-ok") == 4);
}

void test_tcp_online_no_tconn(Fixture& fixture)
{
    Unit unit(fixture, std::string(kTcpSerial));
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(count_tconn(calls) == 0);
    HARMONYOS_CHECK(count_shell(calls, "echo maa-ok") == 1);
    HARMONYOS_CHECK(unit->connected());
}

void test_tcp_tconn_failure_fast(Fixture& fixture)
{
    Unit unit(fixture, std::string(kTcpSerial));
    if (!unit) {
        return;
    }

    const auto start = std::chrono::steady_clock::now();
    HARMONYOS_CHECK(!unit->connect());
    const auto elapsed = std::chrono::steady_clock::now() - start;
    HARMONYOS_CHECK(elapsed < 2000ms);
    HARMONYOS_CHECK(!unit->connected());
    HARMONYOS_CHECK(fixture.monitor_count() == 0);

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(count_tconn(calls) == 1);
    HARMONYOS_CHECK(count_shell(calls, "echo maa-ok") == 1);
}

void test_screencap_slot_reuse_and_cleanup(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    // Prime the fallback once on POSIX: the inline PNG path fails, the file-recv
    // retry succeeds, and the session stays on the reusable slot for the loop.
    fixture.write_control_flag("inline-cap-corrupt");
    for (int frame = 0; frame < 3; ++frame) {
        cv::Mat image;
        HARMONYOS_CHECK(unit->screencap(image));
        HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
        if (frame == 0) {
            fixture.remove_control("inline-cap-corrupt");
        }
    }

    const auto calls = fixture.calls();
    const auto remotes = capture_remotes(calls, "uitest screenCap -p ", ".png");
    HARMONYOS_CHECK(remotes.size() == 3);
    if (remotes.size() == 3) {
        HARMONYOS_CHECK(remotes[0] == remotes[1] && remotes[1] == remotes[2]);
        HARMONYOS_CHECK(remotes.front().starts_with(kDeviceTempDir));
        HARMONYOS_CHECK(count_file_recv(calls, remotes.front()) == 3);
#ifdef _WIN32
        HARMONYOS_CHECK(count_shell(calls, "rm -f '" + remotes.front() + "'") == 0);
#else
        // The priming inline failure removes its slot once before the file-recv
        // fallback starts reusing it.
        HARMONYOS_CHECK(count_shell(calls, "rm -f '" + remotes.front() + "'") == 1);
#endif
    }
    HARMONYOS_CHECK(device_file_count(fixture) == 1);
    HARMONYOS_CHECK(host_temp_file_count() == 0);

    HARMONYOS_CHECK(unit->inactive());
    const auto after = fixture.calls();
    if (remotes.size() == 3) {
#ifdef _WIN32
        HARMONYOS_CHECK(count_shell(after, "rm -f '" + remotes.front() + "'") == 1);
#else
        HARMONYOS_CHECK(count_shell(after, "rm -f '" + remotes.front() + "'") == 2);
#endif
    }
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_screencap_slot_failure_no_stale_frame(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    // Force the POSIX inline path to fall back once so the slot tests exercise
    // the file-recv reuse behavior on both platforms.
    fixture.write_control_flag("inline-cap-corrupt");
    cv::Mat image(1, 1, CV_8UC3);
    HARMONYOS_CHECK(unit->screencap(image));
    fixture.remove_control("inline-cap-corrupt");
    HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
    HARMONYOS_CHECK(device_file_count(fixture) == 1);

    // Device-side capture failure: the stale slot from the previous frame must
    // be deleted immediately instead of being handed out again.
    fixture.write_control_flag("screencap-fail");
    cv::Mat stale(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(stale));
    HARMONYOS_CHECK(stale.cols == 1 && stale.rows == 1);
    HARMONYOS_CHECK(fixture.device_is_empty());
    fixture.remove_control("screencap-fail");

    // Decode failure: a successfully received but corrupt frame must also drop
    // the device-side slot.
    fixture.write_control_flag("decode-corrupt");
    cv::Mat corrupt(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(corrupt));
    HARMONYOS_CHECK(fixture.device_is_empty());
    fixture.remove_control("decode-corrupt");

    // Receive failure: the freshly written slot must be cleaned together with
    // the device file instead of lingering into the next frame.
    fixture.write_control_flag("recv-fail-once");
    cv::Mat unreceived(1, 1, CV_8UC3);
    HARMONYOS_CHECK(!unit->screencap(unreceived));
    HARMONYOS_CHECK(fixture.device_is_empty());

    // Recovery: the next frame captures through the reused slot again.
    cv::Mat recovered;
    HARMONYOS_CHECK(unit->screencap(recovered));
    HARMONYOS_CHECK(!recovered.empty() && recovered.cols == 20 && recovered.rows == 40);
    HARMONYOS_CHECK(device_file_count(fixture) == 1);
    HARMONYOS_CHECK(unit->inactive());
    HARMONYOS_CHECK(fixture.device_is_empty());
    HARMONYOS_CHECK(host_temp_file_count() == 0);
}

void test_framework_sequential_tasks(Fixture& fixture)
{
    const std::string hdc_path = MAA_NS::path_to_utf8_string(fixture.fake());
    auto* controller = MaaHarmonyOSControllerCreate(
        hdc_path.c_str(),
        std::string(kSerial).c_str(),
        MaaHarmonyOSScreencapMethod_Default,
        MaaHarmonyOSInputMethod_Default,
        "{}",
        "");
    HARMONYOS_CHECK(controller != nullptr);
    if (!controller) {
        return;
    }

    const auto connection = MaaControllerPostConnection(controller);
    HARMONYOS_CHECK(MaaControllerWait(controller, connection) == MaaStatus_Succeeded);
    HARMONYOS_CHECK(MaaControllerConnected(controller));

    auto* resource = MaaResourceCreate();
    auto* tasker = MaaTaskerCreate();
    HARMONYOS_CHECK(resource != nullptr && tasker != nullptr);
    if (!resource || !tasker) {
        MaaResourceDestroy(resource);
        MaaTaskerDestroy(tasker);
        MaaControllerDestroy(controller);
        return;
    }

    HARMONYOS_CHECK(MaaResourceOverridePipeline(resource, R"({"T13RSequential":{"recognition":"DirectHit","action":"DoNothing"}})"));
    HARMONYOS_CHECK(MaaTaskerBindResource(tasker, resource));
    HARMONYOS_CHECK(MaaTaskerBindController(tasker, controller));

    const auto monitor_pid = fixture.wait_for_monitor_pid(2s);
    HARMONYOS_CHECK(fixture.wait_for_monitor_count(1));
    const size_t dump_layout_after_connect = fixture.dump_layout_count();
    const size_t monitor_count_after_connect = fixture.monitor_count();
    HARMONYOS_CHECK(dump_layout_after_connect == 1);
    HARMONYOS_CHECK(monitor_count_after_connect == 1);

    for (int task_index = 0; task_index < 2; ++task_index) {
        const auto task_id = MaaTaskerPostTask(tasker, "T13RSequential", "{}");
        HARMONYOS_CHECK(task_id != MaaInvalidId);
        HARMONYOS_CHECK(MaaTaskerWait(tasker, task_id) == MaaStatus_Succeeded);
        // P1: Tasker::post_inactive runs between the two sequential tasks; the
        // controller must stay connected so the second task can succeed.
        HARMONYOS_CHECK(MaaControllerConnected(controller));
    }

    HARMONYOS_CHECK(fixture.dump_layout_count() == dump_layout_after_connect);
    HARMONYOS_CHECK(fixture.monitor_count() == monitor_count_after_connect);

    MaaTaskerDestroy(tasker);
    MaaResourceDestroy(resource);
    MaaControllerDestroy(controller);

    HARMONYOS_CHECK(monitor_pid.has_value());
    if (monitor_pid) {
        HARMONYOS_CHECK(wait_for_process_exit(*monitor_pid));
    }
}

void test_input(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(unit->click(1, 2));
    HARMONYOS_CHECK(unit->swipe(0, 0, 300, 400, 100));
    HARMONYOS_CHECK(unit->click_key(4));
    HARMONYOS_CHECK(unit->input_text("a b'中文"));
    HARMONYOS_CHECK(!unit->touch_down(0, 1, 2, 1));
    HARMONYOS_CHECK(!unit->touch_move(0, 2, 3, 1));
    HARMONYOS_CHECK(!unit->touch_up(0));
    HARMONYOS_CHECK(!unit->key_down(4));
    HARMONYOS_CHECK(!unit->key_up(4));

    const auto commands = shell_commands(fixture.calls(), "uitest uiInput ");
    const std::vector<std::string> expected {
        "uitest uiInput click 1 2",
        "uitest uiInput swipe 0 0 300 400 5000",
        "uitest uiInput keyEvent 2",
        "uitest uiInput text 'a b'\\''中文'",
    };
    if (commands != expected) {
        HARMONYOS_CHECK(false);
        for (const auto& command : commands) {
            std::cerr << "actual input command: " << command << '\n';
        }
    }
}

void test_unmapped_key(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    const auto before = fixture.calls();
    HARMONYOS_CHECK(!unit->click_key(0));
    check_calls(fixture.calls(), before);
}

void test_activity(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(unit->stop_app("com.example.app/ignored.Ability"));

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(count_shell(calls, "bm dump -n 'com.example.app'") == 1);
    HARMONYOS_CHECK(count_shell(calls, "aa start -a 'com.example.app.MainAbility' -b 'com.example.app'") == 2);
    HARMONYOS_CHECK(count_shell(calls, "aa force-stop 'com.example.app'") == 1);
}

void test_activity_failure(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(!unit->start_app("com.example.bad/EntryAbility"));
    HARMONYOS_CHECK(!unit->stop_app("com.example.bad/EntryAbility"));
    const auto calls = fixture.calls();
    HARMONYOS_CHECK(count_shell(calls, "aa start -a 'EntryAbility' -b 'com.example.bad'") == 1);
    HARMONYOS_CHECK(count_shell(calls, "aa force-stop 'com.example.bad'") == 1);
}

void test_activity_recovery(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(unit->start_app("com.example.app"));

    const auto calls = fixture.calls();
    HARMONYOS_CHECK(count_shell(calls, "bm dump -n 'com.example.app'") == 2);
    HARMONYOS_CHECK(count_shell(calls, "aa start -a 'com.example.app.MainAbility' -b 'com.example.app'") == 4);
}

void test_shell_errors(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    std::string output;
    HARMONYOS_CHECK(unit->shell("badcmd", output, 1s));
    HARMONYOS_CHECK(output.find("not found") != std::string::npos);

    output = "unchanged";
    HARMONYOS_CHECK(!unit->shell("fake_nonzero", output, 1s));
    HARMONYOS_CHECK(output == "unchanged");
}

void test_shell_timeout(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    std::string output = "unchanged";
    const auto start = std::chrono::steady_clock::now();
    HARMONYOS_CHECK(!unit->shell("fake_block", output, 100ms));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    HARMONYOS_CHECK(elapsed < 1500ms);
    HARMONYOS_CHECK(output == "unchanged");

    HARMONYOS_CHECK(unit->shell("echo hello", output, 1s));
    HARMONYOS_CHECK(output == "hello\n");
}

void test_missing_path(Fixture& fixture)
{
    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_Default, fixture.root() / "missing" / "hdc");
    if (!unit) {
        return;
    }
    HARMONYOS_CHECK(!unit->connect());
    HARMONYOS_CHECK(!unit->connected());
    std::error_code error;
    HARMONYOS_CHECK(!std::filesystem::exists(fixture.log_path(), error) && !error);
}

void test_path_with_spaces(Fixture& fixture)
{
    const auto directory = fixture.root() / "path with spaces";
    const auto copied = directory / MAA_NS::path("fake hdc" + MAA_NS::path_to_utf8_string(fixture.fake().extension()));
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    HARMONYOS_CHECK(!error);
    if (error) {
        return;
    }
    std::filesystem::copy_file(fixture.fake(), copied, std::filesystem::copy_options::overwrite_existing, error);
    HARMONYOS_CHECK(!error);
    if (error) {
        return;
    }

    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_Default, copied);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    std::string uuid;
    HARMONYOS_CHECK(unit->request_uuid(uuid));
    HARMONYOS_CHECK(uuid == "Fake Model@fake-device");
    HARMONYOS_CHECK(unit->get_info().at("hdc_path").as_string() == MAA_NS::path_to_utf8_string(copied));
}

std::optional<std::string> capture_env_var(const char* name)
{
#ifdef _WIN32
    const auto wide_name = MAA_NS::to_u16(name);
    wchar_t* buffer = nullptr;
    size_t size = 0;
    if (::_wdupenv_s(&buffer, &size, wide_name.c_str()) != 0 || buffer == nullptr) {
        return std::nullopt;
    }
    std::string value = MAA_NS::from_u16(buffer);
    std::free(buffer);
    return value;
#else
    const char* value = std::getenv(name);
    if (!value) {
        return std::nullopt;
    }
    return std::string(value);
#endif
}

void write_env_var(const char* name, const std::optional<std::string>& value)
{
#ifdef _WIN32
    const auto wide_name = MAA_NS::to_u16(name);
    const auto wide_value = value ? MAA_NS::to_u16(*value) : std::wstring();
    HARMONYOS_CHECK(::_wputenv_s(wide_name.c_str(), wide_value.c_str()) == 0);
#else
    if (value) {
        HARMONYOS_CHECK(::setenv(name, value->c_str(), 1) == 0);
    }
    else {
        HARMONYOS_CHECK(::unsetenv(name) == 0);
    }
#endif
}

class ScopedEnvVar
{
public:
    ScopedEnvVar(const char* name, std::string value)
        : name_(name)
        , previous_(capture_env_var(name))
    {
        write_env_var(name_, std::move(value));
    }

    ~ScopedEnvVar() { write_env_var(name_, previous_); }

    ScopedEnvVar(const ScopedEnvVar&) = delete;
    ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
    const char* name_;
    std::optional<std::string> previous_;
};

class ScopedCurrentPath
{
public:
    explicit ScopedCurrentPath(const std::filesystem::path& target)
    {
        std::error_code error;
        previous_ = std::filesystem::current_path(error);
        HARMONYOS_CHECK(!error);
        if (error) {
            return;
        }
        std::filesystem::current_path(target, error);
        HARMONYOS_CHECK(!error);
        changed_ = !error;
    }

    ~ScopedCurrentPath()
    {
        if (!changed_) {
            return;
        }
        std::error_code error;
        std::filesystem::current_path(previous_, error);
        if (error) {
            std::cerr << "failed to restore working directory: " << error.message() << '\n';
        }
    }

    ScopedCurrentPath(const ScopedCurrentPath&) = delete;
    ScopedCurrentPath& operator=(const ScopedCurrentPath&) = delete;

    bool valid() const { return changed_; }

private:
    std::filesystem::path previous_;
    bool changed_ = false;
};

void check_file_recv_calls(
    const std::vector<Call>& calls,
    size_t start_index,
    bool require_jpeg,
    const std::optional<std::filesystem::path>& expected_dir = std::nullopt)
{
    bool saw_json = false;
    bool saw_png = false;
    bool saw_jpeg = false;

    for (size_t index = start_index; index < calls.size(); ++index) {
        const auto& call = calls[index];
        if (call.size() != 6 || call[0] != "-t" || call[2] != "file" || call[3] != "recv") {
            continue;
        }
        const std::string& remote = call[4];
        const std::string& raw_host = call[5];
        if (!harmonyos_test::is_native_absolute_host_path(raw_host)) {
            std::cerr << "non-native file recv host path: " << raw_host << '\n';
        }
        HARMONYOS_CHECK(harmonyos_test::is_native_absolute_host_path(raw_host));
        const auto host = MAA_NS::path(raw_host);
        HARMONYOS_CHECK(host.is_absolute());
        HARMONYOS_CHECK(host.filename() == MAA_NS::path(remote).filename());
        if (expected_dir) {
            std::error_code error;
            const bool same_dir = std::filesystem::equivalent(host.parent_path(), *expected_dir, error);
            if (error || !same_dir) {
                std::cerr << "unexpected file recv directory for " << raw_host << '\n';
            }
            HARMONYOS_CHECK(!error && same_dir);
        }

        saw_json |= remote.ends_with(".json");
        saw_png |= remote.ends_with(".png");
        saw_jpeg |= remote.ends_with(".jpeg");
    }

    HARMONYOS_CHECK(saw_json);
    HARMONYOS_CHECK(saw_png);
    if (require_jpeg) {
        HARMONYOS_CHECK(saw_jpeg);
    }
}

void test_file_recv_host_path(Fixture& fixture)
{
    // Subcase A: default host temporary directory covers both HdcFileTransfer
    // entry points and all three extensions (.json via recv, .png/.jpeg via recv_keep_device).
    {
        fixture.write_control_flag("inline-cap-corrupt");
        Unit screencap_unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
        if (screencap_unit && connect_unit(fixture, screencap_unit)) {
            cv::Mat image;
            HARMONYOS_CHECK(screencap_unit->screencap(image));
            HARMONYOS_CHECK(!image.empty());
        }
        fixture.remove_control("inline-cap-corrupt");
    }
    {
#ifndef _WIN32
        // POSIX defaults to inline snapshot capture; force one fallback into
        // capture_snapshot_via_recv() so the .jpeg recv_keep_device() path runs too.
        fixture.write_control_flag("inline-corrupt");
#endif
        Unit snapshot_unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv);
        if (snapshot_unit && connect_unit(fixture, snapshot_unit)) {
            cv::Mat image;
            HARMONYOS_CHECK(snapshot_unit->screencap(image));
            HARMONYOS_CHECK(!image.empty());
        }
#ifndef _WIN32
        fixture.remove_control("inline-corrupt");
#endif
    }
    check_file_recv_calls(fixture.calls(), 0, true);
    HARMONYOS_CHECK(host_temp_file_count() == 0);
    HARMONYOS_CHECK(fixture.device_is_empty());

#ifdef _WIN32
    // Subcase B (Windows): TMP/TEMP containing forward slashes and a trailing slash
    // must still be normalized to native backslashes without redundant separators.
    {
        std::error_code error;
        const auto slash_tmp = fixture.root() / "slash_tmp";
        std::filesystem::create_directories(slash_tmp, error);
        HARMONYOS_CHECK(!error);
        if (!error) {
            const std::string slash_value = MAA_NS::path_to_utf8_string(slash_tmp) + "/";
            ScopedEnvVar tmp_guard("TMP", slash_value);
            ScopedEnvVar temp_guard("TEMP", slash_value);

            const auto actual_temp = std::filesystem::temp_directory_path(error);
            const bool matches_slash =
                !error && !actual_temp.empty() && std::filesystem::equivalent(actual_temp, slash_tmp, error) && !error;
            HARMONYOS_CHECK(matches_slash);
            if (matches_slash) {
                fixture.write_control_flag("inline-cap-corrupt");
                const size_t before = fixture.calls().size();
                {
                    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
                    if (unit && connect_unit(fixture, unit)) {
                        cv::Mat image;
                        HARMONYOS_CHECK(unit->screencap(image));
                        HARMONYOS_CHECK(!image.empty());
                    }
                }
                fixture.remove_control("inline-cap-corrupt");
                check_file_recv_calls(fixture.calls(), before, false, slash_tmp);
                HARMONYOS_CHECK(temp_file_count_in(slash_tmp) == 0);
                HARMONYOS_CHECK(fixture.device_is_empty());
            }
        }
    }
#endif

    // Subcase C (cross-platform): relative TMPDIR (POSIX) or TMP/TEMP (Windows)
    // must be resolved to an absolute native path before spawning hdc.
    {
        std::error_code error;
        const auto rel_tmp = fixture.root() / "rel_tmp";
        std::filesystem::create_directories(rel_tmp, error);
        HARMONYOS_CHECK(!error);
        if (!error) {
            ScopedCurrentPath cwd_guard(fixture.root());
            HARMONYOS_CHECK(cwd_guard.valid());
            if (cwd_guard.valid()) {
#ifdef _WIN32
                ScopedEnvVar tmp_guard("TMP", "rel_tmp");
                ScopedEnvVar temp_guard("TEMP", "rel_tmp");
#else
                ScopedEnvVar tmpdir_guard("TMPDIR", "rel_tmp");
#endif
                const auto actual_temp = std::filesystem::temp_directory_path(error);
                const bool matches_rel =
                    !error && !actual_temp.empty() && std::filesystem::equivalent(actual_temp, rel_tmp, error) && !error;
                HARMONYOS_CHECK(matches_rel);
                if (matches_rel) {
                    fixture.write_control_flag("inline-cap-corrupt");
                    const size_t before = fixture.calls().size();
                    {
                        Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
                        if (unit && connect_unit(fixture, unit)) {
                            cv::Mat image;
                            HARMONYOS_CHECK(unit->screencap(image));
                            HARMONYOS_CHECK(!image.empty());
                        }
                    }
                    fixture.remove_control("inline-cap-corrupt");
                    check_file_recv_calls(fixture.calls(), before, false, rel_tmp);
                    HARMONYOS_CHECK(temp_file_count_in(rel_tmp) == 0);
                    HARMONYOS_CHECK(fixture.device_is_empty());
                }
            }
        }
    }

#ifndef _WIN32
    // Subcase D (POSIX): a TMPDIR containing `symlink/..` must not have `..`
    // lexically folded (which would redirect writes to a different directory).
    {
        std::error_code error;
        const auto real_parent = fixture.root() / "real_parent";
        const auto real_child = real_parent / "child";
        const auto real_tmp = real_parent / "tmp";
        const auto link_parent = fixture.root() / "link_parent";
        const auto link_path = link_parent / "link";
        std::filesystem::create_directories(real_child, error);
        if (!error) {
            std::filesystem::create_directories(real_tmp, error);
        }
        if (!error) {
            std::filesystem::create_directories(link_parent, error);
        }
        if (!error) {
            std::filesystem::create_directory_symlink(real_child, link_path, error);
        }
        HARMONYOS_CHECK(!error);
        if (!error) {
            const std::string symlink_tmp = MAA_NS::path_to_utf8_string(link_path / ".." / "tmp");
            ScopedEnvVar tmpdir_guard("TMPDIR", symlink_tmp);
            const auto actual_temp = std::filesystem::temp_directory_path(error);
            const bool matches_symlink_tmp =
                !error && !actual_temp.empty() && std::filesystem::equivalent(actual_temp, real_tmp, error) && !error;
            HARMONYOS_CHECK(matches_symlink_tmp);
            if (matches_symlink_tmp) {
                fixture.write_control_flag("inline-cap-corrupt");
                const size_t before = fixture.calls().size();
                {
                    Unit unit(fixture, std::string(kSerial), MaaHarmonyOSScreencapMethod_ScreenCap);
                    if (unit && connect_unit(fixture, unit)) {
                        cv::Mat image;
                        HARMONYOS_CHECK(unit->screencap(image));
                        HARMONYOS_CHECK(!image.empty());
                    }
                }
                fixture.remove_control("inline-cap-corrupt");
                check_file_recv_calls(fixture.calls(), before, false, real_tmp);
                HARMONYOS_CHECK(temp_file_count_in(real_tmp) == 0);
                HARMONYOS_CHECK(fixture.device_is_empty());
            }
        }
    }
#endif
}
} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::cerr << "usage: MaaHarmonyOSFakeTesting <fake-hdc> <scenario>\n";
        return 2;
    }

    const auto fake = MAA_NS::path(MAA_NS::crt_to_utf8(argv[1]));
    const std::string scenario = argv[2];
    Fixture fixture(fake, scenario);
    if (!fixture.valid()) {
        return 1;
    }

    if (scenario == "connect") {
        test_connect(fixture);
    }
    else if (scenario == "connect_none_method") {
        test_connect_none_method(fixture);
    }
    else if (scenario == "connect_log_clean") {
        test_connect_log_clean(fixture);
    }
    else if (scenario == "auto_single") {
        test_auto_single(fixture);
    }
    else if (scenario == "auto_empty" || scenario == "auto_multiple") {
        test_auto_rejected(fixture);
    }
    else if (scenario == "offline") {
        test_offline(fixture);
    }
    else if (scenario == "connect_timeout") {
        test_connect_timeout(fixture);
    }
    else if (scenario == "monitor_exit") {
        test_monitor_exit(fixture);
    }
    else if (scenario == "disconnect_monitor_exit_fail_fast") {
        test_disconnect_monitor_exit_fail_fast(fixture);
    }
    else if (scenario == "find_device") {
        test_find_device(fixture);
    }
    else if (scenario == "find_device_failure") {
        test_find_device_failure(fixture);
    }
    else if (scenario == "find_device_exit_empty") {
        test_find_device_exit_empty(fixture);
    }
    else if (scenario == "find_device_help_output") {
        test_find_device_help_output(fixture);
    }
    else if (scenario == "snapshot" || scenario == "screencap") {
        test_capture(fixture, scenario == "snapshot");
    }
    else if (scenario == "fallback") {
        test_fallback(fixture);
    }
    else if (scenario == "screencap_inline_success") {
        test_screencap_inline_success(fixture);
    }
    else if (scenario == "screencap_inline_corrupt_fallback_and_trip") {
        test_screencap_inline_corrupt_fallback_and_trip(fixture);
    }
    else if (scenario == "screencap_inline_transient_both_fail_no_trip") {
        test_screencap_inline_transient_both_fail_no_trip(fixture);
    }
    else if (scenario == "screencap_png_inline_success") {
        test_screencap_png_inline_success(fixture);
    }
    else if (scenario == "screencap_png_inline_corrupt_fallback_and_trip") {
        test_screencap_png_inline_corrupt_fallback_and_trip(fixture);
    }
    else if (scenario == "screencap_png_inline_transient_both_fail_no_trip") {
        test_screencap_png_inline_transient_both_fail_no_trip(fixture);
    }
    else if (scenario == "tcp_auto_tconn_recover") {
        test_tcp_auto_tconn_recover(fixture);
    }
    else if (scenario == "tcp_online_no_tconn") {
        test_tcp_online_no_tconn(fixture);
    }
    else if (scenario == "tcp_tconn_failure_fast") {
        test_tcp_tconn_failure_fast(fixture);
    }
    else if (scenario == "screencap_slot_reuse_and_cleanup") {
        test_screencap_slot_reuse_and_cleanup(fixture);
    }
    else if (scenario == "screencap_slot_failure_no_stale_frame") {
        test_screencap_slot_failure_no_stale_frame(fixture);
    }
    else if (scenario == "geometry_aspect_change") {
        test_geometry_aspect_change(fixture);
    }
    else if (scenario == "geometry_runtime_resolution") {
        test_geometry_runtime_resolution(fixture);
    }
    else if (scenario == "geometry_smart_resolution") {
        test_geometry_smart_resolution(fixture);
    }
    else if (scenario == "geometry_transient_failure") {
        test_geometry_transient_failure(fixture);
    }
    else if (scenario == "geometry_stale_layout_transition") {
        test_geometry_stale_layout_transition(fixture);
    }
    else if (scenario == "geometry_orientation_flip") {
        test_geometry_orientation_flip(fixture);
    }
    else if (scenario == "geometry_persistent_failure") {
        test_geometry_persistent_failure(fixture);
    }
    else if (scenario == "geometry_late_physical_size") {
        test_geometry_late_physical_size(fixture);
    }
    else if (scenario == "geometry_same_aspect_stale_transition") {
        test_geometry_same_aspect_stale_transition(fixture);
    }
    else if (scenario == "geometry_runtime_smart_resolution_toggle") {
        test_geometry_runtime_smart_resolution_toggle(fixture);
    }
    else if (scenario == "recv_failure" || scenario == "decode_failure") {
        test_capture_failure(fixture, scenario == "decode_failure");
    }
    else if (scenario == "framework_sequential_tasks") {
        test_framework_sequential_tasks(fixture);
    }
    else if (scenario == "input") {
        test_input(fixture);
    }
    else if (scenario == "unmapped_key") {
        test_unmapped_key(fixture);
    }
    else if (scenario == "activity") {
        test_activity(fixture);
    }
    else if (scenario == "activity_failure") {
        test_activity_failure(fixture);
    }
    else if (scenario == "activity_recovery") {
        test_activity_recovery(fixture);
    }
    else if (scenario == "shell_errors") {
        test_shell_errors(fixture);
    }
    else if (scenario == "shell_timeout") {
        test_shell_timeout(fixture);
    }
    else if (scenario == "missing_path") {
        test_missing_path(fixture);
    }
    else if (scenario == "path_with_spaces") {
        test_path_with_spaces(fixture);
    }
    else if (scenario == "file_recv_host_path") {
        test_file_recv_host_path(fixture);
    }
    else {
        std::cerr << "unknown fake hdc scenario: " << scenario << '\n';
        return 2;
    }

    if (harmonyos_test_failures == 0) {
        std::cout << scenario << " passed\n";
    }
    return harmonyos_test_failures == 0 ? 0 : 1;
}
