#include "HarmonyOSDeviceFinder.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <format>
#include <ranges>
#include <string_view>
#include <thread>
#include <tuple>
#include <unordered_set>

#include "MaaToolkit/MaaToolkitDef.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/IOStream/ChildPipeIOStream.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_TOOLKIT_NS_BEGIN

namespace
{
std::string hdc_executable_name()
{
#ifdef _WIN32
    return "hdc.exe";
#else
    return "hdc";
#endif
}

std::string trim(std::string_view text)
{
    const auto is_space = [](unsigned char ch) {
        return std::isspace(ch) != 0;
    };
    const auto begin = std::ranges::find_if_not(text, is_space);
    const auto end = std::find_if_not(text.rbegin(), text.rend(), is_space).base();
    if (begin >= end) {
        return {};
    }
    return std::string(begin, end);
}

// hdc exit codes are unreliable, so a textual error marker decides failure.
bool looks_like_error(std::string_view output)
{
    std::string lower(output);
    std::ranges::transform(lower, lower.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    for (size_t pos = lower.find("no error"); pos != std::string::npos; pos = lower.find("no error", pos)) {
        lower.erase(pos, std::string_view("no error").size());
    }
    constexpr std::string_view kMarkers[] = {
        "fail", "error", "cannot", "offline", "invalid", "not found", "refused", "unsuccessful",
    };
    return std::ranges::any_of(kMarkers, [&](std::string_view marker) { return lower.find(marker) != std::string::npos; });
}

bool looks_like_help(std::string_view output)
{
    std::string lower(output);
    std::ranges::transform(lower, lower.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    constexpr std::string_view kMarkers[] = { "usage", "help", "options:", "command line" };
    return std::ranges::any_of(kMarkers, [&](std::string_view marker) { return lower.find(marker) != std::string::npos; });
}

std::vector<std::string> parse_targets(std::string_view output)
{
    std::vector<std::string> targets;
    size_t begin = 0;
    while (begin <= output.size()) {
        const size_t end = output.find('\n', begin);
        const std::string line = trim(output.substr(begin, end == std::string_view::npos ? end : end - begin));
        begin = end == std::string_view::npos ? output.size() + 1 : end + 1;
        if (line.empty() || line == "[Empty]") {
            continue;
        }
        const size_t separator = line.find_first_of(" \t");
        std::string target = line.substr(0, separator);
        if (!target.empty() && target.front() != '[') {
            targets.emplace_back(std::move(target));
        }
    }
    return targets;
}

enum class HdcRunStatus
{
    ok,
    exited_nonzero,
    timed_out,
    failed,
};

struct HdcRunResult
{
    HdcRunStatus status = HdcRunStatus::failed;
    std::string output;
};

// Runs one bounded hdc command. The caller needs to distinguish a timeout (do
// not retry: the budget would double) from a fast, clean empty answer (the cold
// server case that is worth one retry).
HdcRunResult run_hdc(const std::filesystem::path& hdc_path, const std::vector<std::string>& args, std::chrono::milliseconds timeout)
{
    using namespace std::chrono_literals;
    try {
        MAA_NS::ChildPipeIOStream stream(hdc_path, args);
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (stream.running() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(10ms);
        }
        if (stream.running()) {
            LogWarn << "hdc command did not exit before its timeout" << VAR(hdc_path) << VAR(args) << VAR(timeout);
            std::ignore = stream.release();
            return { HdcRunStatus::timed_out, {} };
        }
        std::string output = stream.read(1s);
        const bool complete = stream.eof();
        const bool exited = stream.release();
        if (!complete) {
            LogWarn << "hdc command output was incomplete" << VAR(hdc_path) << VAR(args);
            return { HdcRunStatus::failed, std::move(output) };
        }
        // hdc exit codes are unreliable (a failure can still exit 0 and a
        // successful shell can propagate a nonzero command status), so most
        // judgement is left to the output text; the caller still inspects the
        // status to distinguish timeouts from fast failures.
        return { exited ? HdcRunStatus::ok : HdcRunStatus::exited_nonzero, std::move(output) };
    }
    catch (const std::exception& e) {
        LogError << "failed to run hdc" << VAR(hdc_path) << VAR(args) << e.what();
    }
    catch (...) {
        LogError << "failed to run hdc" << VAR(hdc_path) << VAR(args);
    }
    return { HdcRunStatus::failed, {} };
}

std::optional<std::filesystem::path> environment_path(const char* name)
{
#ifdef _WIN32
    // _wgetenv() is flagged as unsafe by MSVC (warnings are errors in this
    // build), so use the _wdupenv_s variant and free the buffer ourselves.
    const auto wide_name = MAA_NS::to_u16(name);
    wchar_t* buffer = nullptr;
    size_t size = 0;
    if (::_wdupenv_s(&buffer, &size, wide_name.c_str()) != 0 || buffer == nullptr) {
        return std::nullopt;
    }
    std::filesystem::path value(buffer);
    std::free(buffer);
    if (value.empty()) {
        return std::nullopt;
    }
    return value;
#else
    const char* value = std::getenv(name);
    if (!value || !*value) {
        return std::nullopt;
    }
    return MAA_NS::path(value);
#endif
}

void append_candidate(
    std::vector<std::filesystem::path>& candidates,
    std::unordered_set<std::string>& seen,
    const std::filesystem::path& candidate)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(candidate, error) || error) {
        return;
    }
    const auto canonical = std::filesystem::weakly_canonical(candidate, error);
    const auto& key = error ? candidate : canonical;
    if (!seen.emplace(MAA_NS::path_to_utf8_string(key)).second) {
        return;
    }
    candidates.emplace_back(canonical);
}

// <sdk>/openharmony/<version>/toolchains/hdc style installations.
void append_versioned_sdk_candidates(
    std::vector<std::filesystem::path>& candidates,
    std::unordered_set<std::string>& seen,
    const std::filesystem::path& sdk_root)
{
    std::error_code error;
    std::filesystem::directory_iterator iterator(sdk_root, error);
    if (error) {
        return;
    }
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end) {
        if (iterator->is_directory(error) && !error) {
            append_candidate(candidates, seen, iterator->path() / "toolchains" / hdc_executable_name());
        }
        iterator.increment(error);
    }
}

void append_sdk_root_candidates(
    std::vector<std::filesystem::path>& candidates,
    std::unordered_set<std::string>& seen,
    const std::filesystem::path& root)
{
    const std::string exe = hdc_executable_name();
    append_candidate(candidates, seen, root / "toolchains" / exe);
    append_candidate(candidates, seen, root / exe);
    append_candidate(candidates, seen, root / "openharmony" / "toolchains" / exe);
    append_candidate(candidates, seen, root / "default" / "openharmony" / "toolchains" / exe);
    append_versioned_sdk_candidates(candidates, seen, root);
    append_versioned_sdk_candidates(candidates, seen, root / "openharmony");
    append_versioned_sdk_candidates(candidates, seen, root / "Huawei" / "Sdk" / "openharmony");
}

} // namespace

std::vector<std::filesystem::path> HarmonyOSDeviceFinder::search_hdc_paths()
{
    std::vector<std::filesystem::path> candidates;
    std::unordered_set<std::string> seen;

    for (const char* name : { "OHOS_SDK_HOME", "DEVECO_SDK_HOME", "HARMONYOS_SDK_HOME", "HDC_HOME" }) {
        if (const auto root = environment_path(name)) {
            append_sdk_root_candidates(candidates, seen, *root);
        }
    }

#if MAAUTILS_HAS_BOOST_PROCESS
    if (const auto on_path = boost::process::search_path("hdc"); !on_path.empty()) {
        append_candidate(candidates, seen, on_path);
    }
#endif

#ifdef _WIN32
    if (const auto local_app_data = environment_path("LOCALAPPDATA")) {
        append_versioned_sdk_candidates(candidates, seen, *local_app_data / "Huawei" / "Sdk" / "openharmony");
    }
    if (const auto program_files = environment_path("ProgramFiles")) {
        append_candidate(
            candidates,
            seen,
            *program_files / "Huawei" / "DevEco Studio" / "sdk" / "default" / "openharmony" / "toolchains" / "hdc.exe");
    }
#elif defined(__APPLE__)
    append_candidate(candidates, seen, "/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/toolchains/hdc");
    if (const auto home = environment_path("HOME")) {
        append_versioned_sdk_candidates(candidates, seen, *home / "Library" / "Huawei" / "Sdk" / "openharmony");
    }
#else
    if (const auto home = environment_path("HOME")) {
        append_versioned_sdk_candidates(candidates, seen, *home / "Huawei" / "Sdk" / "openharmony");
        append_candidate(candidates, seen, *home / "command-line-tools" / "sdk" / "default" / "openharmony" / "toolchains" / "hdc");
    }
#endif

    return candidates;
}

std::optional<std::vector<std::string>> HarmonyOSDeviceFinder::list_targets(const std::filesystem::path& hdc_path)
{
    // hdc 3.2.0f may answer the very first command of a freshly restarted server
    // with rc=0 and empty stdout; one bounded retry keeps discovery usable on a
    // cold server. A timeout is NOT retried: that would double the blocking
    // budget, and an exited-uncleanly-with-empty-output hdc is unavailable.
    bool saw_clean_output = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto result = run_hdc(hdc_path, { "list", "targets" }, std::chrono::milliseconds(20000));
        if (result.status == HdcRunStatus::timed_out) {
            LogWarn << "hdc list targets timed out; not retrying" << VAR(hdc_path);
            return std::nullopt;
        }
        if (result.status == HdcRunStatus::failed) {
            continue;
        }
        if (result.status == HdcRunStatus::exited_nonzero && trim(result.output).empty()) {
            LogWarn << "hdc list targets exited unsuccessfully without output" << VAR(hdc_path) << VAR(attempt);
            return std::nullopt;
        }
        if (looks_like_error(result.output) || looks_like_help(result.output)) {
            LogWarn << "hdc list targets returned an error/help text" << VAR(hdc_path) << VAR(attempt);
            continue;
        }
        if (trim(result.output).empty()) {
            LogWarn << "hdc list targets returned no output" << VAR(hdc_path) << VAR(attempt);
            saw_clean_output = true;
            continue;
        }
        return parse_targets(result.output);
    }
    if (saw_clean_output) {
        // The command ran cleanly but never reported a target: "hdc works, no
        // device online" rather than "hdc unavailable".
        return std::vector<std::string> {};
    }
    return std::nullopt;
}

HarmonyOSDevice HarmonyOSDeviceFinder::probe_device(const std::filesystem::path& hdc_path, const std::string& serial)
{
    HarmonyOSDevice device {
        .name = serial,
        .hdc_path = hdc_path,
        .hdc_serial = serial,
        .screencap_methods = MaaHarmonyOSScreencapMethod_Default,
        .input_methods = MaaHarmonyOSInputMethod_Default,
        .config = json::object {},
    };

    // Lightweight model query: a plain `hdc shell` without a session/monitor, so
    // discovery never grabs the device-side uitest service nor pays a connection
    // handshake. An empty or failed read keeps the bare serial as the name.
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto result = run_hdc(hdc_path, { "-t", serial, "shell", "param get const.product.model" }, std::chrono::milliseconds(20000));
        if (result.status == HdcRunStatus::timed_out) {
            LogWarn << "HarmonyOS device model query timed out; keeping the serial as name" << VAR(hdc_path) << VAR(serial);
            return device;
        }
        if (result.status == HdcRunStatus::failed || looks_like_error(result.output) || looks_like_help(result.output)) {
            LogWarn << "failed to read the HarmonyOS device model" << VAR(hdc_path) << VAR(serial) << VAR(attempt);
            continue;
        }
        const std::string model = trim(result.output);
        if (!model.empty()) {
            device.name = std::format("{} ({})", model, serial);
            return device;
        }
    }
    return device;
}

HarmonyOSDeviceFinder::Discovery HarmonyOSDeviceFinder::find_specified(const std::filesystem::path& hdc_path)
{
    Discovery discovery;

    std::error_code error;
    if (hdc_path.empty() || !std::filesystem::is_regular_file(hdc_path, error) || error) {
        LogError << "hdc executable not found" << VAR(hdc_path) << VAR(error);
        return discovery;
    }

    const auto serials = list_targets(hdc_path);
    if (!serials) {
        LogError << "hdc list targets failed" << VAR(hdc_path);
        return discovery;
    }

    discovery.found = true;
    discovery.devices.reserve(serials->size());
    for (const auto& serial : *serials) {
        discovery.devices.emplace_back(probe_device(hdc_path, serial));
    }
    return discovery;
}

HarmonyOSDeviceFinder::Discovery HarmonyOSDeviceFinder::find()
{
    Discovery discovery;

    const auto candidates = search_hdc_paths();
    if (candidates.empty()) {
        LogWarn << "no hdc executable found in PATH or known SDK locations";
        return discovery;
    }

    // Different SDK installations can point at the same HDC server. Enumerate
    // every working candidate and keep the first occurrence of each serial.
    std::unordered_set<std::string> seen_serials;
    bool any_hdc_worked = false;
    for (const auto& hdc_path : candidates) {
        const auto serials = list_targets(hdc_path);
        if (!serials) {
            continue;
        }
        any_hdc_worked = true;
        for (const auto& serial : *serials) {
            if (!seen_serials.emplace(serial).second) {
                LogInfo << "duplicate HarmonyOS serial skipped" << VAR(serial) << VAR(hdc_path);
                continue;
            }
            discovery.devices.emplace_back(probe_device(hdc_path, serial));
        }
    }

    discovery.found = any_hdc_worked;
    if (!any_hdc_worked) {
        LogError << "every candidate hdc executable failed to list targets" << VAR(candidates.size());
    }
    else if (discovery.devices.empty()) {
        LogInfo << "hdc works but no HarmonyOS device is online" << VAR(candidates.size());
    }
    else {
        LogInfo << "HarmonyOS devices discovered" << VAR(discovery.devices.size()) << VAR(candidates.size());
    }
    return discovery;
}

MAA_TOOLKIT_NS_END
