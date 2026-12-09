#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <MaaControlUnit/MaaControlUnitAPI.h>
#include <MaaFramework/MaaAPI.h>
#include <meojson/json.hpp>

#include "MaaUtils/Encoding.h"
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
using Call = std::vector<std::string>;

namespace
{
constexpr std::string_view kSerial = "fake-device";
constexpr std::string_view kDeviceTempDir = "/data/local/tmp/";

std::string environment(const char* name)
{
#ifdef _WIN32
    const auto wide_name = MAA_NS::to_u16(name);
    wchar_t* buffer = nullptr;
    size_t size = 0;
    if (::_wdupenv_s(&buffer, &size, wide_name.c_str()) != 0 || buffer == nullptr) {
        return {};
    }
    std::string value = MAA_NS::from_u16(buffer);
    std::free(buffer);
    return value;
#else
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string {};
#endif
}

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

class Fixture
{
public:
    Fixture(std::filesystem::path fake, std::string scenario)
        : fake_(std::move(fake))
        , scenario_(std::move(scenario))
        , root_(MAA_NS::path(environment("MAA_FAKE_HDC_ROOT")))
    {
        safe_root_ = !root_.empty() && root_.is_absolute() && root_.filename() == MAA_NS::path(scenario_)
                     && root_.parent_path().filename() == MAA_NS::path("fake-hdc");
        HARMONYOS_CHECK(safe_root_);
        if (!safe_root_) {
            return;
        }

        std::error_code error;
        std::filesystem::remove_all(root_, error);
        HARMONYOS_CHECK(!error);
        if (error) {
            return;
        }
        std::filesystem::create_directories(root_ / "device", error);
        HARMONYOS_CHECK(!error);
        valid_ = !error;
    }

    ~Fixture()
    {
        if (!safe_root_) {
            return;
        }
        std::error_code error;
        std::filesystem::remove_all(root_, error);
        if (error) {
            std::cerr << "failed to remove fake hdc sandbox: " << error.message() << '\n';
        }
    }

    bool valid() const { return valid_; }

    const std::filesystem::path& fake() const { return fake_; }

    const std::filesystem::path& root() const { return root_; }

    std::filesystem::path device() const { return root_ / "device"; }

    std::filesystem::path log_path() const { return root_ / "argv.jsonl"; }

    std::vector<Call> calls() const
    {
        std::ifstream log(log_path(), std::ios::binary);
        if (!log) {
            return {};
        }
        const std::string content { std::istreambuf_iterator<char>(log), std::istreambuf_iterator<char>() };
        const size_t last_newline = content.rfind('\n');
        if (last_newline == std::string::npos) {
            return {};
        }

        std::vector<Call> result;
        size_t begin = 0;
        while (begin <= last_newline) {
            const size_t end = content.find('\n', begin);
            if (end == std::string::npos || end > last_newline) {
                break;
            }
            const std::string_view line(content.data() + begin, end - begin);
            begin = end + 1;
            if (line.empty()) {
                continue;
            }

            const auto record = json::parse(line);
            if (!record || !record->is_object()) {
                HARMONYOS_CHECK(false);
                continue;
            }
            const auto* args = record->find_value("argv");
            if (!args || !args->is_array() || !args->all<std::string>()) {
                HARMONYOS_CHECK(false);
                continue;
            }
            result.emplace_back(args->as<Call>());
        }
        return result;
    }

private:
    std::filesystem::path fake_;
    std::string scenario_;
    std::filesystem::path root_;
    bool safe_root_ = false;
    bool valid_ = false;
};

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

bool shell_command(const Call& call, std::string_view command)
{
    return call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3] == command;
}

size_t count_shell(const std::vector<Call>& calls, std::string_view command)
{
    return static_cast<size_t>(std::ranges::count_if(calls, [&](const Call& call) { return shell_command(call, command); }));
}

std::vector<std::string> shell_commands(const std::vector<Call>& calls, std::string_view prefix = {})
{
    std::vector<std::string> result;
    for (const auto& call : calls) {
        if (call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3].starts_with(prefix)) {
            result.emplace_back(call[3]);
        }
    }
    return result;
}

// Windows CI occasionally needs more than 2 s to start the fake hdc child and
// flush its argv log under load; the per-case CTest timeout still caps this.
bool wait_for_monitor_count(const Fixture& fixture, size_t expected, std::chrono::milliseconds timeout = 5s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (count_shell(fixture.calls(), "cat") >= expected) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return count_shell(fixture.calls(), "cat") >= expected;
}

void write_size_control(const Fixture& fixture, std::string_view name, const cv::Size& size)
{
    std::ofstream output(fixture.root() / MAA_NS::path(std::string(name)), std::ios::binary | std::ios::trunc);
    output << size.width << 'x' << size.height;
    HARMONYOS_CHECK(output.good());
}

void remove_control(const Fixture& fixture, std::string_view name)
{
    std::error_code error;
    std::filesystem::remove(fixture.root() / MAA_NS::path(std::string(name)), error);
    HARMONYOS_CHECK(!error);
}

void write_control_flag(const Fixture& fixture, std::string_view name)
{
    std::ofstream output(fixture.root() / MAA_NS::path(std::string(name)), std::ios::binary | std::ios::trunc);
    output << '1';
    HARMONYOS_CHECK(output.good());
}

size_t dump_layout_count(const Fixture& fixture)
{
    return shell_commands(fixture.calls(), "uitest dumpLayout -p ").size();
}

cv::Size capture_size(Unit& unit)
{
    cv::Mat image;
    HARMONYOS_CHECK(unit->screencap(image));
    HARMONYOS_CHECK(!image.empty());
    return image.empty() ? cv::Size {} : image.size();
}

std::optional<long long> read_monitor_pid(const Fixture& fixture)
{
    std::ifstream input(fixture.root() / "monitor.pid", std::ios::binary);
    if (!input) {
        return std::nullopt;
    }
    long long pid = 0;
    input >> pid;
    if (!input || pid <= 0) {
        return std::nullopt;
    }
    return pid;
}

std::optional<long long>
    wait_for_monitor_pid(const Fixture& fixture, std::optional<long long> previous = std::nullopt, std::chrono::milliseconds timeout = 2s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto pid = read_monitor_pid(fixture);
        if (pid && pid != previous) {
            return pid;
        }
        std::this_thread::sleep_for(10ms);
    }
    const auto pid = read_monitor_pid(fixture);
    if (pid && pid != previous) {
        return pid;
    }
    return std::nullopt;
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

bool connect_unit(const Fixture& fixture, Unit& unit, size_t monitor_count = 1)
{
    const bool connected = unit->connect();
    HARMONYOS_CHECK(connected);
    HARMONYOS_CHECK(unit->connected());
    if (connected) {
        HARMONYOS_CHECK(wait_for_monitor_count(fixture, monitor_count));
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

bool device_is_empty(const Fixture& fixture)
{
    std::error_code error;
    const auto iter = std::filesystem::directory_iterator(fixture.device(), error);
    return !error && iter == std::filesystem::directory_iterator();
}

void check_device_empty(const Fixture& fixture)
{
    HARMONYOS_CHECK(device_is_empty(fixture));
}

std::optional<std::string> unique_remote(const std::vector<Call>& calls, std::string_view operation, std::string_view extension)
{
    const std::string prefix = std::string(operation) + "'";
    const std::string suffix = std::string(extension) + "'";
    std::optional<std::string> result;
    size_t count = 0;
    for (const auto& command : shell_commands(calls, operation)) {
        if (!command.starts_with(prefix) || !command.ends_with(suffix) || command.size() <= prefix.size() + suffix.size()) {
            continue;
        }
        result = command.substr(prefix.size(), command.size() - prefix.size() - 1);
        ++count;
    }
    HARMONYOS_CHECK(count == 1);
    if (count != 1 || !result || !result->starts_with(kDeviceTempDir)) {
        HARMONYOS_CHECK(false);
        return std::nullopt;
    }
    return result;
}

void check_transfer_cleanup(const Fixture& fixture, const std::vector<Call>& calls, const std::string& remote)
{
    size_t receive_count = 0;
    std::filesystem::path host;
    for (const auto& call : calls) {
        if (call.size() == 6 && call[0] == "-t" && call[2] == "file" && call[3] == "recv" && call[4] == remote) {
            ++receive_count;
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

        HARMONYOS_CHECK(wait_for_monitor_pid(fixture).has_value());
        const size_t dump_layout_after_connect = shell_commands(fixture.calls(), "uitest dumpLayout -p ").size();
        HARMONYOS_CHECK(dump_layout_after_connect == 1);

        // P1: inactive() only cleans leftover temporary files. The monitor and
        // the physical-size cache must survive repeated calls.
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
        check_construction_info(unit, kSerial);
        check_device_empty(fixture);

        cv::Mat image(1, 1, CV_8UC3);
        HARMONYOS_CHECK(unit->screencap(image));
        HARMONYOS_CHECK(!image.empty() && image.cols == 20 && image.rows == 40);
        HARMONYOS_CHECK(shell_commands(fixture.calls(), "uitest dumpLayout -p ").size() == dump_layout_after_connect);
        check_device_empty(fixture);

        // P1: a failed device-side removal leaves the temporary file registered,
        // and the next inactive() must retry the cleanup. Without this the test
        // would only ever see an already-empty device directory.
        write_control_flag(fixture, "rm-fail-once");
        cv::Mat second(1, 1, CV_8UC3);
        HARMONYOS_CHECK(unit->screencap(second));
        HARMONYOS_CHECK(!second.empty() && second.cols == 20 && second.rows == 40);
        HARMONYOS_CHECK(!device_is_empty(fixture));
        HARMONYOS_CHECK(unit->inactive());
        HARMONYOS_CHECK(unit->connected());
        HARMONYOS_CHECK(device_is_empty(fixture));

        // P1: an explicit reconnect replaces the old monitor instead of
        // reusing it, and the session state is rebuilt.
        const auto old_pid = read_monitor_pid(fixture);
        HARMONYOS_CHECK(old_pid.has_value());
        HARMONYOS_CHECK(unit->connect());
        HARMONYOS_CHECK(unit->connected());
        HARMONYOS_CHECK(wait_for_monitor_count(fixture, 2));
        monitor_pid = wait_for_monitor_pid(fixture, old_pid);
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
    HARMONYOS_CHECK(count_shell(fixture.calls(), "cat") == 0);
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
    HARMONYOS_CHECK(wait_for_monitor_count(fixture, 1));
}

void test_disconnect_monitor_exit_fail_fast(Fixture& fixture)
{
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    const auto first_monitor = wait_for_monitor_pid(fixture);
    HARMONYOS_CHECK(first_monitor.has_value());

    // Leave one device-side temporary file registered before the link dies: the
    // one-shot rm failure stands in for an rm that could not run while
    // disconnected, so only the reconnect cleanup can remove it.
    write_control_flag(fixture, "rm-fail-once");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(20, 40));
    HARMONYOS_CHECK(!device_is_empty(fixture));

    // Populate the ability cache before the link dies: a reconnect clears it, so
    // the first start afterwards must resolve the ability again.
    HARMONYOS_CHECK(unit->start_app("com.example.app"));

    // Make the fake `hdc shell cat` monitor exit, as if the link died
    // mid-session: the controller lives on, only the monitor process goes away.
    write_control_flag(fixture, "monitor-exit");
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
    remove_control(fixture, "monitor-exit");
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(device_is_empty(fixture));
    if (first_monitor) {
        HARMONYOS_CHECK(wait_for_monitor_pid(fixture, *first_monitor).has_value());
    }
    HARMONYOS_CHECK(wait_for_monitor_count(fixture, 2));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(20, 40));
    HARMONYOS_CHECK(unit->click(2, 2));

    // The monitor can also die while the model query is in flight: the query
    // reports failure after the monitor is gone, and request_uuid() must return
    // false instead of degrading to the bare serial.
    write_control_flag(fixture, "uuid-disconnect");
    std::string mid_query_uuid;
    HARMONYOS_CHECK(!unit->request_uuid(mid_query_uuid));
    HARMONYOS_CHECK(mid_query_uuid.empty());
    const auto race_deadline = std::chrono::steady_clock::now() + 2s;
    while (unit->connected() && std::chrono::steady_clock::now() < race_deadline) {
        std::this_thread::sleep_for(10ms);
    }
    HARMONYOS_CHECK(!unit->connected());

    // Final reconnect restores every operation.
    remove_control(fixture, "uuid-disconnect");
    remove_control(fixture, "monitor-exit");
    HARMONYOS_CHECK(unit->connect());
    HARMONYOS_CHECK(unit->connected());
    HARMONYOS_CHECK(wait_for_monitor_count(fixture, 3));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(20, 40));
    HARMONYOS_CHECK(unit->request_uuid(uuid) && uuid == "Fake Model@fake-device");

    const std::string dump_command = "bm dump -n 'com.example.app'";
    const size_t dumps_before = count_shell(fixture.calls(), dump_command);
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(count_shell(fixture.calls(), dump_command) == dumps_before + 1);
    HARMONYOS_CHECK(unit->start_app("com.example.app"));
    HARMONYOS_CHECK(count_shell(fixture.calls(), dump_command) == dumps_before + 1);
    HARMONYOS_CHECK(unit->stop_app("com.example.app"));

    check_device_empty(fixture);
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
    const auto remote = unique_remote(calls, snapshot ? "snapshot_display -f " : "uitest screenCap -p ", snapshot ? ".jpeg" : ".png");
    if (remote) {
        check_transfer_cleanup(fixture, calls, *remote);
    }
    HARMONYOS_CHECK(shell_commands(calls, snapshot ? "uitest screenCap -p " : "snapshot_display -f ").empty());
    check_device_empty(fixture);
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
    const auto failed = unique_remote(calls, "snapshot_display -f ", ".jpeg");
    const auto captured = unique_remote(calls, "uitest screenCap -p ", ".png");
    if (failed) {
        HARMONYOS_CHECK(count_shell(calls, "rm -f '" + *failed + "'") >= 1);
    }
    HARMONYOS_CHECK(captured.has_value());
    if (captured) {
        check_transfer_cleanup(fixture, calls, *captured);
    }
    check_device_empty(fixture);
}

void test_geometry_aspect_change(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1080, 2400));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // Foldable unfolds into another portrait geometry after connect().
    write_size_control(fixture, "dump-layout-size", cv::Size(1800, 2000));
    write_size_control(fixture, "snapshot-size", cv::Size(1800, 2000));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);
}

void test_geometry_runtime_resolution(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    write_size_control(fixture, "snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));

    // Same aspect ratio resolution switch while the session is running.
    write_size_control(fixture, "dump-layout-size", cv::Size(752, 1629));
    write_size_control(fixture, "snapshot-size", cv::Size(752, 1629));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);
}

void test_geometry_smart_resolution(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    write_size_control(fixture, "snapshot-size", cv::Size(720, 1560));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }

    for (int frame = 0; frame < 3; ++frame) {
        HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    }
    // Smart-resolution scaling must not trigger any extra dumpLayout.
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);
}

void test_geometry_transient_failure(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    write_size_control(fixture, "snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    write_size_control(fixture, "dump-layout-size", cv::Size(752, 1629));
    write_size_control(fixture, "snapshot-size", cv::Size(752, 1629));
    write_control_flag(fixture, "dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    // The first retry happens on the very next frame, so a transient failure
    // during the geometry change self-heals immediately.
    remove_control(fixture, "dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);
}

void test_geometry_stale_layout_transition(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1080, 2400));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // Foldable unfolds to 1800x2000 while dumpLayout still reports the old
    // portrait geometry during the transition animation.
    write_size_control(fixture, "snapshot-size", cv::Size(1800, 2000));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    // The next frame sees the updated bounds and recovers on the immediate retry.
    write_size_control(fixture, "dump-layout-size", cv::Size(1800, 2000));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);
}

void test_geometry_orientation_flip(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // The device rotates to landscape while dumpLayout still reports the
    // portrait layout during the rotation animation.
    write_size_control(fixture, "snapshot-size", cv::Size(2444, 1128));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(2444, 1128));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    // The next frame sees the landscape layout and refreshes without stretching.
    write_size_control(fixture, "dump-layout-size", cv::Size(2444, 1128));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(2444, 1128));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(2444, 1128));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);
}

void test_geometry_persistent_failure(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1080, 2400));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // The device unfolds to 1800x2000 while dumpLayout keeps failing.
    write_size_control(fixture, "snapshot-size", cv::Size(1800, 2000));
    write_control_flag(fixture, "dump-layout-fail");
    for (int frame = 0; frame < 10; ++frame) {
        // A stale physical size must never force a non-uniform stretch.
        HARMONYOS_CHECK(capture_size(unit) == cv::Size(1800, 2000));
    }
    // Exponential backoff: retries on frames 1, 2, 4 and 8 only.
    HARMONYOS_CHECK(dump_layout_count(fixture) == 5);
}

void test_geometry_late_physical_size(Fixture& fixture)
{
    write_control_flag(fixture, "dump-layout-fail");
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    write_size_control(fixture, "snapshot-size", cv::Size(720, 1560));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // No physical size is known yet, so the raw frame is returned as-is.
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(720, 1560));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    remove_control(fixture, "dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);
}

void test_geometry_same_aspect_stale_transition(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    write_size_control(fixture, "snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // Same orientation and aspect ratio, so only the raw size reveals the
    // switch; the first dumpLayout still reports the previous bounds. Locking
    // the new raw size here would freeze the stale geometry forever.
    write_size_control(fixture, "snapshot-size", cv::Size(752, 1629));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 2);

    // The transition ends: the single recheck sees the new bounds and the
    // output switches to them.
    write_size_control(fixture, "dump-layout-size", cv::Size(752, 1629));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);

    // A failed dumpLayout during the recheck is not a verdict: the next
    // successful old-bounds result must be rechecked again instead of being
    // confirmed one frame too early (which would freeze the stale bounds).
    write_size_control(fixture, "snapshot-size", cv::Size(564, 1222));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 4);

    write_control_flag(fixture, "dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 5);

    remove_control(fixture, "dump-layout-fail");
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(752, 1629));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 6);

    write_size_control(fixture, "dump-layout-size", cv::Size(564, 1222));
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(564, 1222));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 7);

    HARMONYOS_CHECK(capture_size(unit) == cv::Size(564, 1222));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 7);
}

void test_geometry_runtime_smart_resolution_toggle(Fixture& fixture)
{
    write_size_control(fixture, "dump-layout-size", cv::Size(1128, 2444));
    write_size_control(fixture, "snapshot-size", cv::Size(1128, 2444));
    Unit unit(fixture);
    if (!unit || !connect_unit(fixture, unit)) {
        return;
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);
    HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    HARMONYOS_CHECK(dump_layout_count(fixture) == 1);

    // Smart resolution is enabled while the session is running: the raw frame
    // shrinks but the physical bounds keep the original geometry. Two
    // dumpLayouts confirm the change, then steady state costs none.
    write_size_control(fixture, "snapshot-size", cv::Size(720, 1560));
    for (int frame = 0; frame < 4; ++frame) {
        HARMONYOS_CHECK(capture_size(unit) == cv::Size(1128, 2444));
    }
    HARMONYOS_CHECK(dump_layout_count(fixture) == 3);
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
    check_device_empty(fixture);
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

    const auto monitor_pid = wait_for_monitor_pid(fixture);
    HARMONYOS_CHECK(wait_for_monitor_count(fixture, 1));
    const size_t dump_layout_after_connect = shell_commands(fixture.calls(), "uitest dumpLayout -p ").size();
    const size_t monitor_count_after_connect = count_shell(fixture.calls(), "cat");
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

    HARMONYOS_CHECK(shell_commands(fixture.calls(), "uitest dumpLayout -p ").size() == dump_layout_after_connect);
    HARMONYOS_CHECK(count_shell(fixture.calls(), "cat") == monitor_count_after_connect);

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
    else if (scenario == "snapshot" || scenario == "screencap") {
        test_capture(fixture, scenario == "snapshot");
    }
    else if (scenario == "fallback") {
        test_fallback(fixture);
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
    else {
        std::cerr << "unknown fake hdc scenario: " << scenario << '\n';
        return 2;
    }

    if (harmonyos_test_failures == 0) {
        std::cout << scenario << " passed\n";
    }
    return harmonyos_test_failures == 0 ? 0 : 1;
}
