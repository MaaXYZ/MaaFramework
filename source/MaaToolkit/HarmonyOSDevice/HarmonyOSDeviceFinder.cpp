#include "HarmonyOSDeviceFinder.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>

#include "LibraryHolder/ControlUnit.h"
#include "MaaControlUnit/ControlUnitAPI.h"
#include "MaaToolkit/MaaToolkitDef.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/IOStream/BoostIO.hpp"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_TOOLKIT_NS_BEGIN

namespace
{
using namespace std::chrono_literals;

constexpr std::chrono::milliseconds kDiscoveryBudget = 15s;
constexpr std::chrono::milliseconds kListTargetsTimeout = 5s;
constexpr std::chrono::milliseconds kModelQueryTimeout = 3s;

std::string hdc_executable_name()
{
#ifdef _WIN32
    return "hdc.exe";
#else
    return "hdc";
#endif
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

std::optional<std::filesystem::path> resolve_absolute_hdc_path(const std::filesystem::path& hdc_path)
{
    std::error_code error;
    if (hdc_path.empty() || !std::filesystem::is_regular_file(hdc_path, error) || error) {
        return std::nullopt;
    }
    const auto canonical = std::filesystem::weakly_canonical(hdc_path, error);
    if (!error && !canonical.empty()) {
        return canonical;
    }
    error.clear();
    const auto absolute = std::filesystem::absolute(hdc_path, error);
    if (!error && !absolute.empty()) {
        return absolute;
    }
    return hdc_path;
}

class HdcPathCollector
{
public:
    void add_candidate(const std::filesystem::path& candidate)
    {
        const auto resolved = resolve_absolute_hdc_path(candidate);
        if (!resolved) {
            return;
        }
        if (!seen_.emplace(MAA_NS::path_to_utf8_string(*resolved)).second) {
            return;
        }
        candidates_.emplace_back(*resolved);
    }

    // <sdk>/openharmony/<version>/toolchains/hdc style installations.
    void add_versioned_sdk(const std::filesystem::path& sdk_root)
    {
        std::error_code error;
        std::filesystem::directory_iterator iterator(sdk_root, error);
        if (error) {
            return;
        }
        const std::filesystem::directory_iterator end;
        while (!error && iterator != end) {
            if (iterator->is_directory(error) && !error) {
                add_candidate(iterator->path() / "toolchains" / hdc_executable_name());
            }
            iterator.increment(error);
        }
    }

    void add_sdk_root(const std::filesystem::path& root)
    {
        const std::string exe = hdc_executable_name();
        add_candidate(root / "toolchains" / exe);
        add_candidate(root / exe);
        add_candidate(root / "openharmony" / "toolchains" / exe);
        add_candidate(root / "default" / "openharmony" / "toolchains" / exe);
        add_versioned_sdk(root);
        add_versioned_sdk(root / "openharmony");
        add_versioned_sdk(root / "Huawei" / "Sdk" / "openharmony");
    }

    std::vector<std::filesystem::path> take() { return std::move(candidates_); }

private:
    std::vector<std::filesystem::path> candidates_;
    std::unordered_set<std::string> seen_;
};

std::chrono::milliseconds remaining_budget(std::chrono::steady_clock::time_point deadline, std::chrono::milliseconds cap)
{
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
    if (remaining <= 0ms) {
        return 0ms;
    }
    return std::min(remaining, cap);
}

bool discover_with_hdc(
    const std::filesystem::path& absolute_hdc_path,
    std::chrono::steady_clock::time_point deadline,
    std::unordered_set<std::string>& seen_serials,
    std::vector<HarmonyOSDevice>& devices)
{
    const auto list_timeout = remaining_budget(deadline, kListTargetsTimeout);
    if (list_timeout <= 0ms) {
        LogWarn << "HarmonyOS discovery budget exhausted before listing targets" << VAR(absolute_hdc_path);
        return false;
    }

    const std::string hdc_utf8 = MAA_NS::path_to_utf8_string(absolute_hdc_path);
    auto unit = MAA_NS::HarmonyOSControlUnitLibraryHolder::create_control_unit(
        hdc_utf8.c_str(),
        "",
        MaaHarmonyOSScreencapMethod_None,
        MaaHarmonyOSInputMethod_None,
        "{}",
        "");
    if (!unit) {
        LogError << "failed to create HarmonyOS control unit for discovery" << VAR(absolute_hdc_path);
        return false;
    }

    std::vector<std::string> serials;
    if (!unit->find_device(serials, list_timeout)) {
        LogError << "hdc list targets failed" << VAR(absolute_hdc_path);
        return false;
    }

    devices.reserve(devices.size() + serials.size());
    for (const auto& serial : serials) {
        if (!seen_serials.emplace(serial).second) {
            LogInfo << "duplicate HarmonyOS serial skipped" << VAR(serial) << VAR(absolute_hdc_path);
            continue;
        }

        HarmonyOSDevice device {
            .name = serial,
            .hdc_path = absolute_hdc_path,
            .hdc_serial = serial,
            .screencap_methods = MaaHarmonyOSScreencapMethod_Default,
            .input_methods = MaaHarmonyOSInputMethod_Default,
            .config = json::object { },
        };

        const auto model_timeout = remaining_budget(deadline, kModelQueryTimeout);
        if (model_timeout > 0ms) {
            std::string model;
            if (unit->query_device_model(serial, model, model_timeout) && !model.empty()) {
                device.name = std::format("{} ({})", model, serial);
            }
            else {
                LogWarn << "HarmonyOS model query failed or timed out; keeping serial as name" << VAR(absolute_hdc_path) << VAR(serial);
            }
        }
        else {
            LogWarn << "HarmonyOS discovery budget exhausted; keeping serial as name" << VAR(absolute_hdc_path) << VAR(serial);
        }
        devices.emplace_back(std::move(device));
    }

    return true;
}

} // namespace

std::vector<std::filesystem::path> HarmonyOSDeviceFinder::search_hdc_paths()
{
    HdcPathCollector collector;

    for (const char* name : { "OHOS_SDK_HOME", "DEVECO_SDK_HOME", "HARMONYOS_SDK_HOME", "HDC_HOME" }) {
        if (const auto root = environment_path(name)) {
            collector.add_sdk_root(*root);
        }
    }

#if MAAUTILS_HAS_BOOST_PROCESS
    if (const auto on_path = boost::process::search_path("hdc"); !on_path.empty()) {
        collector.add_candidate(on_path);
    }
#endif

#ifdef _WIN32
    if (const auto local_app_data = environment_path("LOCALAPPDATA")) {
        collector.add_versioned_sdk(*local_app_data / "Huawei" / "Sdk" / "openharmony");
    }
    if (const auto program_files = environment_path("ProgramFiles")) {
        collector.add_candidate(*program_files / "Huawei" / "DevEco Studio" / "sdk" / "default" / "openharmony" / "toolchains" / "hdc.exe");
    }
#elif defined(__APPLE__)
    collector.add_candidate("/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/toolchains/hdc");
    if (const auto home = environment_path("HOME")) {
        collector.add_versioned_sdk(*home / "Library" / "Huawei" / "Sdk" / "openharmony");
    }
#else
    if (const auto home = environment_path("HOME")) {
        collector.add_versioned_sdk(*home / "Huawei" / "Sdk" / "openharmony");
        collector.add_candidate(*home / "command-line-tools" / "sdk" / "default" / "openharmony" / "toolchains" / "hdc");
    }
#endif

    return collector.take();
}

HarmonyOSDeviceFinder::Discovery HarmonyOSDeviceFinder::find_specified(const std::filesystem::path& hdc_path)
{
    Discovery discovery;

    const auto absolute_path = resolve_absolute_hdc_path(hdc_path);
    if (!absolute_path) {
        LogError << "hdc executable not found" << VAR(hdc_path);
        return discovery;
    }

    const auto deadline = std::chrono::steady_clock::now() + kDiscoveryBudget;
    std::unordered_set<std::string> seen_serials;
    discovery.found = discover_with_hdc(*absolute_path, deadline, seen_serials, discovery.devices);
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
    // every working candidate within a single shared budget and keep the first
    // occurrence of each serial.
    const auto deadline = std::chrono::steady_clock::now() + kDiscoveryBudget;
    std::unordered_set<std::string> seen_serials;
    bool any_hdc_worked = false;
    for (const auto& hdc_path : candidates) {
        if (remaining_budget(deadline, kListTargetsTimeout) <= 0ms) {
            LogWarn << "HarmonyOS discovery budget exhausted; stopping candidate scan" << VAR(candidates.size());
            break;
        }
        if (discover_with_hdc(hdc_path, deadline, seen_serials, discovery.devices)) {
            any_hdc_worked = true;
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
