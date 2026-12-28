#include "HarmonyOSDeviceFinder.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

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
constexpr std::chrono::milliseconds kEmulatorProbeBudget = 500ms;
constexpr std::chrono::milliseconds kEmulatorTconnTimeout = 3s;
// DevEco Studio emulators register loopback hdc targets. The two observed
// versions (6.1.1.350 and 26.0.0.402) both used 5555; 5554/5557 cover the
// additional legacy local targets documented for the emulator.
constexpr std::array<std::string_view, 3> kEmulatorCandidateSerials = {
    "127.0.0.1:5555",
    "127.0.0.1:5554",
    "127.0.0.1:5557",
};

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

std::string lowercase_ascii(std::string_view text)
{
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return result;
}

bool is_emulator_process_name(std::string_view name)
{
    const auto lower = lowercase_ascii(name);
    return lower == "emulator" || lower == "emulator.exe" || lower.starts_with("qemu-system");
}

enum class EmulatorLayout
{
    None,
    ToolsEmulator, // <root>/tools/emulator[/...]/<exe>
    EmulatorDir,   // <root>/emulator[/...]/<exe>
    BinDir,        // <root>/bin/<exe>
};

struct EmulatorInstallRoot
{
    std::filesystem::path root;
    EmulatorLayout layout = EmulatorLayout::None;
};

EmulatorInstallRoot find_emulator_install_root(const std::filesystem::path& emulator_path)
{
    const auto dir = emulator_path.parent_path();
    if (dir.empty()) {
        return {};
    }

    constexpr int kMaxEmulatorSubdirDepth = 3;
    auto current = dir;
    for (int depth = 0; depth <= kMaxEmulatorSubdirDepth && !current.empty(); ++depth) {
        const auto name = lowercase_ascii(MAA_NS::path_to_utf8_string(current.filename()));
        if (name == "emulator") {
            const auto parent = current.parent_path();
            if (parent.empty() || parent == current) {
                return {};
            }
            if (lowercase_ascii(MAA_NS::path_to_utf8_string(parent.filename())) == "tools") {
                const auto grandparent = parent.parent_path();
                if (grandparent.empty() || grandparent == parent) {
                    return {};
                }
                return { grandparent, EmulatorLayout::ToolsEmulator };
            }
            return { parent, EmulatorLayout::EmulatorDir };
        }
        const auto parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = parent;
    }

    if (lowercase_ascii(MAA_NS::path_to_utf8_string(dir.filename())) == "bin") {
        const auto parent = dir.parent_path();
        if (!parent.empty() && parent != dir) {
            return { parent, EmulatorLayout::BinDir };
        }
    }

    return {};
}

std::optional<std::filesystem::path> find_hdc_under_root(const std::filesystem::path& install_root)
{
    std::error_code error;
    const auto candidate = install_root / "sdk" / "default" / "openharmony" / "toolchains" / hdc_executable_name();
    if (std::filesystem::is_regular_file(candidate, error) && !error) {
        return candidate;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> find_hdc_beside_emulator(const std::filesystem::path& emulator_path)
{
    const auto install = find_emulator_install_root(emulator_path);
    if (install.layout == EmulatorLayout::None) {
        return std::nullopt;
    }
    return find_hdc_under_root(install.root);
}

bool is_harmonyos_install_name(std::string_view lower_name)
{
    return lower_name.find("deveco") != std::string_view::npos || lower_name.find("harmonyos") != std::string_view::npos
           || lower_name.find("openharmony") != std::string_view::npos;
}

bool is_huawei_emulator_path(const std::filesystem::path& path)
{
    const auto install = find_emulator_install_root(path);
    if (install.layout == EmulatorLayout::None) {
        return false;
    }

    // A bundled HarmonyOS hdc directly under the emulator's install root is the
    // strongest signal and covers renamed install dirs and command-line-tools.
    if (find_hdc_under_root(install.root).has_value()) {
        return true;
    }

    // Without a bundled hdc, only accept known DevEco / HarmonyOS install roots
    // directly owning tools/emulator or emulator; never match arbitrary parent
    // directories such as C:/Users/Huawei/Android/emulator/emulator.exe.
    if (install.layout == EmulatorLayout::BinDir) {
        return false;
    }

    const auto root_name = lowercase_ascii(MAA_NS::path_to_utf8_string(install.root.filename()));
    if (is_harmonyos_install_name(root_name)) {
        return true;
    }

    const auto parent = install.root.parent_path();
    if (parent.empty() || parent == install.root) {
        return false;
    }
    const auto parent_name = lowercase_ascii(MAA_NS::path_to_utf8_string(parent.filename()));

    // macOS bundle layout: DevEco-Studio*.app/Contents/tools/emulator/Emulator
    if (install.layout == EmulatorLayout::ToolsEmulator && root_name == "contents" && is_harmonyos_install_name(parent_name)) {
        return true;
    }

    // Standalone Huawei SDK layout: .../Huawei/Sdk/emulator/.../Emulator with a
    // sibling openharmony SDK directory (distinguishes it from Android Sdk under
    // a Windows user profile named "Huawei").
    if (install.layout == EmulatorLayout::EmulatorDir && root_name == "sdk" && parent_name == "huawei") {
        std::error_code error;
        return std::filesystem::is_directory(install.root / "openharmony", error) && !error;
    }

    return false;
}

std::vector<std::filesystem::path> find_harmonyos_emulator_process_paths()
{
    std::vector<std::filesystem::path> paths;
    for (const auto& process : MAA_NS::list_processes()) {
        if (!is_emulator_process_name(process.name)) {
            continue;
        }
        auto path = MAA_NS::get_process_path(process.pid);
        if (!path || !is_huawei_emulator_path(*path)) {
            continue;
        }
        LogInfo << "HarmonyOS emulator process found" << VAR(process.pid) << VAR(process.name) << VAR(*path);
        paths.emplace_back(std::move(*path));
    }
    return paths;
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

    void add_emulator_installations(const std::vector<std::filesystem::path>& emulator_paths)
    {
        for (const auto& emulator_path : emulator_paths) {
            if (const auto hdc = find_hdc_beside_emulator(emulator_path)) {
                add_candidate(*hdc);
            }
        }
    }

    std::vector<std::filesystem::path> take() { return std::move(candidates_); }

private:
    std::vector<std::filesystem::path> candidates_;
    std::unordered_set<std::string> seen_;
};

std::vector<std::filesystem::path> find_emulator_hdc_paths(const std::vector<std::filesystem::path>& emulator_paths)
{
    HdcPathCollector collector;
    collector.add_emulator_installations(emulator_paths);
    return collector.take();
}

std::chrono::milliseconds remaining_budget(std::chrono::steady_clock::time_point deadline, std::chrono::milliseconds cap)
{
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
    if (remaining <= 0ms) {
        return 0ms;
    }
    return std::min(remaining, cap);
}

std::shared_ptr<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI> create_discovery_unit(const std::filesystem::path& absolute_hdc_path)
{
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
    }
    return unit;
}

void append_device_from_serial(
    MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI& unit,
    const std::filesystem::path& absolute_hdc_path,
    const std::string& serial,
    std::chrono::steady_clock::time_point deadline,
    std::unordered_set<std::string>& seen_serials,
    std::vector<HarmonyOSDevice>& devices)
{
    if (!seen_serials.emplace(serial).second) {
        LogInfo << "duplicate HarmonyOS serial skipped" << VAR(serial) << VAR(absolute_hdc_path);
        return;
    }

    HarmonyOSDevice device {
        .name = serial,
        .hdc_path = absolute_hdc_path,
        .hdc_serial = serial,
        .screencap_methods = MaaHarmonyOSScreencapMethod_Default,
        .input_methods = MaaHarmonyOSInputMethod_Default,
        .config = json::object {},
    };

    const auto model_timeout = remaining_budget(deadline, kModelQueryTimeout);
    if (model_timeout > 0ms) {
        std::string model;
        if (unit.query_device_model(serial, model, model_timeout) && !model.empty()) {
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

std::optional<boost::asio::ip::tcp::endpoint> parse_tcp_target(const std::string& serial)
{
    const auto colon = serial.rfind(':');
    if (colon == std::string::npos) {
        return std::nullopt;
    }

    const std::string host = serial.substr(0, colon);
    const std::string port_text = serial.substr(colon + 1);
    int port = 0;
    const auto [ptr, error] = std::from_chars(port_text.data(), port_text.data() + port_text.size(), port);
    if (error != std::errc {} || ptr != port_text.data() + port_text.size() || port <= 0 || port > 65535) {
        return std::nullopt;
    }

    boost::system::error_code address_error;
    const auto address = boost::asio::ip::make_address(host, address_error);
    if (address_error) {
        return std::nullopt;
    }
    return boost::asio::ip::tcp::endpoint(address, static_cast<std::uint16_t>(port));
}

std::vector<std::string> filter_reachable_serials(const std::vector<std::string>& serials, std::chrono::milliseconds budget)
{
    if (serials.empty() || budget <= 0ms) {
        return {};
    }

    boost::asio::io_context context;
    std::vector<std::unique_ptr<boost::asio::ip::tcp::socket>> sockets;
    std::vector<bool> reachable(serials.size(), false);

    for (size_t index = 0; index < serials.size(); ++index) {
        const auto endpoint = parse_tcp_target(serials[index]);
        if (!endpoint) {
            continue;
        }
        sockets.emplace_back(std::make_unique<boost::asio::ip::tcp::socket>(context));
        sockets.back()->async_connect(*endpoint, [&reachable, index](const boost::system::error_code& error) {
            reachable[index] = !error;
        });
    }

    if (!sockets.empty()) {
        context.run_for(budget);
    }

    std::vector<std::string> result;
    for (size_t index = 0; index < serials.size(); ++index) {
        if (reachable[index]) {
            result.emplace_back(serials[index]);
        }
        else {
            LogInfo << "skip unreachable HarmonyOS emulator candidate" << VAR(serials[index]);
        }
    }
    return result;
}

void discover_emulator_fallback(
    const std::filesystem::path& absolute_hdc_path,
    std::chrono::steady_clock::time_point deadline,
    std::unordered_set<std::string>& seen_serials,
    std::vector<HarmonyOSDevice>& devices)
{
    std::vector<std::string> candidates;
    for (const auto candidate : kEmulatorCandidateSerials) {
        std::string serial(candidate);
        if (!seen_serials.contains(serial)) {
            candidates.emplace_back(std::move(serial));
        }
    }
    if (candidates.empty()) {
        return;
    }

    const auto probe_budget = remaining_budget(deadline, kEmulatorProbeBudget);
    if (probe_budget <= 0ms) {
        LogWarn << "HarmonyOS discovery budget exhausted before emulator port probe" << VAR(absolute_hdc_path);
        return;
    }

    const auto reachable = filter_reachable_serials(candidates, probe_budget);
    if (reachable.empty()) {
        LogInfo << "no reachable HarmonyOS emulator candidate" << VAR(absolute_hdc_path);
        return;
    }

    auto unit = create_discovery_unit(absolute_hdc_path);
    if (!unit) {
        return;
    }

    bool any_tconn = false;
    for (const auto& serial : reachable) {
        const auto tconn_timeout = remaining_budget(deadline, kEmulatorTconnTimeout);
        if (tconn_timeout <= 0ms) {
            LogWarn << "HarmonyOS discovery budget exhausted before emulator tconn" << VAR(absolute_hdc_path);
            break;
        }
        if (MAA_NS::HarmonyOSControlUnitLibraryHolder::try_connect_target(unit, serial.c_str(), tconn_timeout.count())) {
            any_tconn = true;
        }
    }
    if (!any_tconn) {
        LogInfo << "no HarmonyOS emulator tconn attempt succeeded" << VAR(absolute_hdc_path);
        return;
    }

    const auto list_timeout = remaining_budget(deadline, kListTargetsTimeout);
    if (list_timeout <= 0ms) {
        LogWarn << "HarmonyOS discovery budget exhausted before emulator relist" << VAR(absolute_hdc_path);
        return;
    }

    std::vector<std::string> serials;
    if (!unit->find_device(serials, list_timeout)) {
        LogWarn << "failed to list targets after emulator tconn" << VAR(absolute_hdc_path);
        return;
    }
    for (const auto& serial : serials) {
        append_device_from_serial(*unit, absolute_hdc_path, serial, deadline, seen_serials, devices);
    }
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

    auto unit = create_discovery_unit(absolute_hdc_path);
    if (!unit) {
        return false;
    }

    std::vector<std::string> serials;
    if (!unit->find_device(serials, list_timeout)) {
        LogError << "hdc list targets failed" << VAR(absolute_hdc_path);
        return false;
    }

    for (const auto& serial : serials) {
        append_device_from_serial(*unit, absolute_hdc_path, serial, deadline, seen_serials, devices);
    }

    return true;
}

} // namespace

std::vector<std::filesystem::path> HarmonyOSDeviceFinder::search_hdc_paths(const std::vector<std::filesystem::path>& emulator_paths)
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

    // A running emulator tells us exactly which DevEco installation owns it.
    // Derive its bundled hdc without turning this into general versioned path
    // discovery (which remains T32's responsibility).
    collector.add_emulator_installations(emulator_paths);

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
    if (discovery.found) {
        const auto emulator_paths = find_harmonyos_emulator_process_paths();
        if (!emulator_paths.empty()) {
            discover_emulator_fallback(*absolute_path, deadline, seen_serials, discovery.devices);
        }
    }
    return discovery;
}

HarmonyOSDeviceFinder::Discovery HarmonyOSDeviceFinder::find()
{
    Discovery discovery;

    const auto deadline = std::chrono::steady_clock::now() + kDiscoveryBudget;
    const auto emulator_paths = find_harmonyos_emulator_process_paths();
    const auto candidates = search_hdc_paths(emulator_paths);
    if (candidates.empty()) {
        LogWarn << "no hdc executable found in PATH or known SDK locations";
        return discovery;
    }

    // Different SDK installations can point at the same HDC server. Enumerate
    // every working candidate within a single shared budget and keep the first
    // occurrence of each serial.
    std::unordered_set<std::string> seen_serials;
    bool any_hdc_worked = false;
    std::vector<std::filesystem::path> working_hdc_paths;
    for (const auto& hdc_path : candidates) {
        if (remaining_budget(deadline, kListTargetsTimeout) <= 0ms) {
            LogWarn << "HarmonyOS discovery budget exhausted; stopping candidate scan" << VAR(candidates.size());
            break;
        }
        if (discover_with_hdc(hdc_path, deadline, seen_serials, discovery.devices)) {
            any_hdc_worked = true;
            working_hdc_paths.emplace_back(hdc_path);
        }
    }

    if (any_hdc_worked && !emulator_paths.empty()) {
        // Recovery must use the hdc that belongs to the running emulator first;
        // an earlier PATH or SDK candidate may list unrelated devices but fail
        // to connect the emulator. Fall back to other working candidates only
        // after that, still within the shared deadline.
        auto recovery_paths = find_emulator_hdc_paths(emulator_paths);
        std::unordered_set<std::string> queued_paths;
        for (const auto& path : recovery_paths) {
            queued_paths.emplace(MAA_NS::path_to_utf8_string(path));
        }
        for (const auto& path : working_hdc_paths) {
            if (queued_paths.emplace(MAA_NS::path_to_utf8_string(path)).second) {
                recovery_paths.emplace_back(path);
            }
        }
        for (const auto& hdc_path : recovery_paths) {
            if (remaining_budget(deadline, kListTargetsTimeout) <= 0ms) {
                LogWarn << "HarmonyOS discovery budget exhausted; stopping emulator recovery" << VAR(recovery_paths.size());
                break;
            }
            discover_emulator_fallback(hdc_path, deadline, seen_serials, discovery.devices);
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
