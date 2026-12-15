// Offline discovery tests for the MaaToolkit HarmonyOS device API.
//
// Every scenario drives the real MaaToolkit C API through MaaHarmonyOSFakeHdc;
// the test process flips MAA_FAKE_HDC_SCENARIO / MAA_FAKE_HDC_ROOT before each
// phase, so the hdc child processes spawned by the library see the requested
// fake behaviour.

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <MaaToolkit/MaaToolkitAPI.h>

#include "FakeHdcFixture.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/Platform.h"
#include "TestUtils.h"

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace
{
using namespace std::chrono_literals;

#ifdef _WIN32
constexpr const char* kFakeHdcName = "hdc.exe";
#else
constexpr const char* kFakeHdcName = "hdc";
#endif

constexpr std::string_view kFreshDeviceName = "Fake Model (fake-alpha)";
constexpr std::string_view kSecondDeviceName = "Fake Model (fake-beta)";

constexpr char kPathSeparator =
#ifdef _WIN32
    ';';
#else
    ':';
#endif

// On a macOS host with DevEco Studio installed, the finder probes its fixed
// /Applications/.../hdc path explicitly; no environment override can hide it, so
// the "exactly these fake devices" expectations cannot hold there. Skip those
// cases instead of producing a false red.
[[maybe_unused]] bool host_has_fixed_macos_hdc()
{
#if defined(__APPLE__)
    std::error_code error;
    return std::filesystem::is_regular_file("/Applications/DevEco-Studio.app/Contents/sdk/default/openharmony/toolchains/hdc", error)
           && !error;
#else
    return false;
#endif
}

std::optional<std::string> optional_environment(const char* name)
{
    const std::string value = harmonyos_test::environment(name);
    if (value.empty()) {
        return std::nullopt;
    }
    return value;
}

// The fake hdc is copied into sandbox dirs on Windows, where the DLLs only load
// if their build directory stays on PATH. CMake passes it via
// MAA_TOOLKIT_TEST_DLL_PATH (that directory contains no `hdc` executable, so
// keeping it on PATH cannot leak a discovery candidate).
std::string with_fake_hdc_dll_path(std::string path)
{
    const std::string dll_dir = harmonyos_test::environment("MAA_TOOLKIT_TEST_DLL_PATH");
    if (dll_dir.empty()) {
        return path;
    }
    if (!path.empty()) {
        path += kPathSeparator;
    }
    path += dll_dir;
    return path;
}

void set_environment(const char* name, const std::string& value)
{
#ifdef _WIN32
    // Use the wide API so non-ASCII sandbox/build directories survive the
    // UTF-8 <-> UTF-16 round trip consistently with harmonyos_test::environment().
    HARMONYOS_CHECK(::_wputenv_s(MAA_NS::to_u16(name).c_str(), MAA_NS::to_u16(value).c_str()) == 0);
#else
    HARMONYOS_CHECK(::setenv(name, value.c_str(), 1) == 0);
#endif
}

void unset_environment(const char* name)
{
#ifdef _WIN32
    HARMONYOS_CHECK(::_wputenv_s(MAA_NS::to_u16(name).c_str(), L"") == 0);
#else
    HARMONYOS_CHECK(::unsetenv(name) == 0);
#endif
}

long long current_process_id()
{
#ifdef _WIN32
    return static_cast<long long>(_getpid());
#else
    return static_cast<long long>(::getpid());
#endif
}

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

class Sandbox
{
public:
    Sandbox()
    {
        for (const char* name : kManagedEnvVars) {
            saved_env_.emplace_back(name, optional_environment(name));
        }

        std::error_code error;
        base_ = std::filesystem::temp_directory_path(error) / ("maa_toolkit_test_" + std::to_string(current_process_id()));
        HARMONYOS_CHECK(!error);
        if (error) {
            return;
        }
        std::filesystem::remove_all(base_, error);
        HARMONYOS_CHECK(!error);
        std::filesystem::create_directories(base_, error);
        valid_ = !error;
        HARMONYOS_CHECK(valid_);
    }

    ~Sandbox()
    {
        if (!valid_) {
            return;
        }
        restore_environment();
        std::error_code error;
        std::filesystem::remove_all(base_, error);
        if (error) {
            std::cerr << "failed to remove the test sandbox: " << error.message() << '\n';
        }
    }

    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;

    bool valid() const { return valid_; }

    const std::filesystem::path& base() const { return base_; }

    // MAA_FAKE_HDC_ROOT must look like .../fake-hdc/<scenario>.
    std::filesystem::path prepare_scenario(const std::string& scenario)
    {
        const auto root = base_ / "fake-hdc" / scenario;
        std::error_code error;
        std::filesystem::remove_all(root, error);
        HARMONYOS_CHECK(!error);
        std::filesystem::create_directories(root / "device", error);
        HARMONYOS_CHECK(!error);
        set_environment("MAA_FAKE_HDC_SCENARIO", scenario);
        set_environment("MAA_FAKE_HDC_ROOT", MAA_NS::path_to_utf8_string(root));
        return root;
    }

    // Copies the fake hdc into <base>/auto-sdk/openharmony/toolchains/hdc so the
    // environment-variable search path can find it without touching PATH.
    std::filesystem::path prepare_auto_sdk(const std::filesystem::path& fake_hdc)
    {
        isolate_search_paths();
        const auto toolchains = base_ / "auto-sdk" / "openharmony" / "toolchains";
        std::error_code error;
        std::filesystem::create_directories(toolchains, error);
        HARMONYOS_CHECK(!error);
        const auto target = toolchains / kFakeHdcName;
        std::filesystem::copy_file(fake_hdc, target, std::filesystem::copy_options::overwrite_existing, error);
        HARMONYOS_CHECK(!error);
        set_environment("OHOS_SDK_HOME", MAA_NS::path_to_utf8_string(base_ / "auto-sdk"));
        return target;
    }

    // Copies the fake hdc into <base>/path-sdk/hdc and puts only that directory
    // on PATH, so `Find()` can see a second working hdc candidate.
    void prepare_path_sdk(const std::filesystem::path& fake_hdc)
    {
        const auto path_sdk = base_ / "path-sdk";
        std::error_code error;
        std::filesystem::create_directories(path_sdk, error);
        HARMONYOS_CHECK(!error);
        std::filesystem::copy_file(fake_hdc, path_sdk / kFakeHdcName, std::filesystem::copy_options::overwrite_existing, error);
        HARMONYOS_CHECK(!error);
        set_environment("PATH", with_fake_hdc_dll_path(MAA_NS::path_to_utf8_string(path_sdk)));
    }

    // Creates an executable `hdc` shell script on PATH that reports one extra,
    // distinct device. Used on POSIX to prove Find() aggregates candidates
    // (a first-candidate-only implementation would return 2 instead of 3).
    void prepare_path_script()
    {
        // Keep the script candidate in its own directory so it never overwrites
        // the binary copy used by the de-duplication case, whatever the order.
        const auto path_sdk = base_ / "path-script";
        std::error_code error;
        std::filesystem::create_directories(path_sdk, error);
        HARMONYOS_CHECK(!error);
        const auto script = path_sdk / "hdc";
        {
            std::ofstream out(script, std::ios::binary | std::ios::trunc);
            out << "#!/bin/sh\n";
            out << "case \"$*\" in\n";
            out << "  \"list targets\") echo fake-gamma ;;\n";
            out << "  *\"param get const.product.model\"*) echo Gamma Model ;;\n";
            out << "esac\n";
            out << "exit 0\n";
            HARMONYOS_CHECK(out.good());
        }
        std::filesystem::permissions(
            script,
            std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
            std::filesystem::perm_options::add,
            error);
        HARMONYOS_CHECK(!error);
        set_environment("PATH", with_fake_hdc_dll_path(MAA_NS::path_to_utf8_string(path_sdk)));
    }

    // Neutralizes every environment-based search location (SDK env vars, PATH,
    // HOME, and Windows LOCALAPPDATA / ProgramFiles) so host SDK installations
    // cannot leak into auto-discovery assertions.
    void isolate_search_paths()
    {
        std::error_code error;
        const auto empty_sdk = base_ / "empty-sdk";
        const auto empty_home = base_ / "empty-home";
        const auto empty_path = base_ / "empty-path";
        const auto empty_local_appdata = base_ / "empty-local-appdata";
        const auto empty_program_files = base_ / "empty-program-files";
        std::filesystem::create_directories(empty_home, error);
        std::filesystem::create_directories(empty_path, error);
        std::filesystem::create_directories(empty_local_appdata, error);
        std::filesystem::create_directories(empty_program_files, error);
        HARMONYOS_CHECK(!error);
        const std::string empty_sdk_text = MAA_NS::path_to_utf8_string(empty_sdk);
        set_environment("OHOS_SDK_HOME", empty_sdk_text);
        set_environment("DEVECO_SDK_HOME", empty_sdk_text);
        set_environment("HARMONYOS_SDK_HOME", empty_sdk_text);
        set_environment("HDC_HOME", empty_sdk_text);
        set_environment("PATH", with_fake_hdc_dll_path(MAA_NS::path_to_utf8_string(empty_path)));
        set_environment("HOME", MAA_NS::path_to_utf8_string(empty_home));
        set_environment("LOCALAPPDATA", MAA_NS::path_to_utf8_string(empty_local_appdata));
        set_environment("ProgramFiles", MAA_NS::path_to_utf8_string(empty_program_files));
    }

    void restore_environment()
    {
        for (const auto& [name, value] : saved_env_) {
            if (value) {
                set_environment(name, *value);
            }
            else {
                unset_environment(name);
            }
        }
    }

private:
    static constexpr const char* kManagedEnvVars[] = {
        "MAA_FAKE_HDC_SCENARIO", "MAA_FAKE_HDC_ROOT", "OHOS_SDK_HOME", "DEVECO_SDK_HOME", "HARMONYOS_SDK_HOME", "HDC_HOME", "HOME", "PATH",
        "LOCALAPPDATA",          "ProgramFiles",
    };

    std::filesystem::path base_;
    bool valid_ = false;
    std::vector<std::pair<const char*, std::optional<std::string>>> saved_env_;
};

void write_control_flag(const std::filesystem::path& root, std::string_view name)
{
    std::ofstream flag(root / MAA_NS::path(std::string(name)), std::ios::binary | std::ios::trunc);
    flag << '1';
    HARMONYOS_CHECK(flag.good());
}

std::string accessor(const char* (*getter)(const MaaToolkitHarmonyOSDevice*), const MaaToolkitHarmonyOSDevice* device)
{
    const char* value = getter(device);
    return value ? std::string(value) : std::string { };
}

void test_argument_validation(Sandbox& sandbox)
{
    std::ignore = sandbox;
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(nullptr) == 0);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListAt(nullptr, 0) == nullptr);
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFind(nullptr));
    MaaToolkitHarmonyOSDeviceListDestroy(nullptr);

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(nullptr, list));
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified("", list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListAt(list, 0) == nullptr);

    // Null device accessors must be safe and return the documented neutral values.
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetName, nullptr).empty());
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetHdcPath, nullptr).empty());
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetHdcSerial, nullptr).empty());
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetConfig, nullptr).empty());
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceGetScreencapMethods(nullptr) == MaaHarmonyOSScreencapMethod_None);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceGetInputMethods(nullptr) == MaaHarmonyOSInputMethod_None);

    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_missing_hdc_path(Sandbox& sandbox)
{
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto missing = MAA_NS::path_to_utf8_string(sandbox.base() / "definitely-missing-hdc");
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(missing.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_no_online_device(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("auto_empty");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_list_targets_failure(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device_failure");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void check_device(
    const MaaToolkitHarmonyOSDevice* device,
    std::string_view expected_name,
    std::string_view expected_serial,
    std::string_view expected_hdc_filename)
{
    HARMONYOS_CHECK(device != nullptr);
    if (!device) {
        return;
    }
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetName, device) == expected_name);
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetHdcSerial, device) == expected_serial);
    HARMONYOS_CHECK(
        std::filesystem::path(accessor(MaaToolkitHarmonyOSDeviceGetHdcPath, device)).filename().string() == expected_hdc_filename);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceGetScreencapMethods(device) == MaaHarmonyOSScreencapMethod_Default);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceGetInputMethods(device) == MaaHarmonyOSInputMethod_Default);
    HARMONYOS_CHECK(accessor(MaaToolkitHarmonyOSDeviceGetConfig, device) == "{}");
}

void test_list_targets_exit_empty_and_help(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }

    // Direct Toolkit C API coverage for nonzero exit without output and help text.
    sandbox.prepare_scenario("find_device_exit_empty");
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);

    sandbox.prepare_scenario("find_device_help_output");
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);

    // An initial empty output followed by an explicit failure or help text on
    // retry must fail (attempt 0 must not mask the retry error).
    {
        const auto root = sandbox.prepare_scenario("find_device_failure");
        write_control_flag(root, "list-empty-once");
        HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
        HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    }
    {
        const auto root = sandbox.prepare_scenario("find_device_help_output");
        write_control_flag(root, "list-empty-once");
        HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
        HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    }

    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_permission_denied_rejected(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }

    sandbox.prepare_scenario("find_device_permission_denied");
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);

    // Nonzero exit with "Permission denied" during model query must degrade to
    // the bare serial instead of formatting "Permission denied (fake-alpha)".
    const auto root = sandbox.prepare_scenario("find_device");
    write_control_flag(root, "model-permission-denied");
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), "fake-alpha", "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), "fake-beta", "fake-beta", fake_hdc.filename().string());

    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_unauthorized_devices_filtered(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device_unauthorized");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_large_output_no_deadlock(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device_large_output");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    const auto start = std::chrono::steady_clock::now();
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    HARMONYOS_CHECK(elapsed < 4s);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_descendant_holds_stdout_times_out(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device_descendant_holds_stdout");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    const auto start = std::chrono::steady_clock::now();
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    // The descendant holds stdout for 12 s; bounded streaming read must time out
    // around kListTargetsTimeout (5 s) rather than waiting for the descendant.
    HARMONYOS_CHECK(elapsed < 10s);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_bare_relative_hdc_path(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device");
    const auto cwd_dir = sandbox.base() / "cwd-hdc";
    std::error_code error;
    std::filesystem::create_directories(cwd_dir, error);
    HARMONYOS_CHECK(!error);
    const auto local_hdc = cwd_dir / kFakeHdcName;
    std::filesystem::copy_file(fake_hdc, local_hdc, std::filesystem::copy_options::overwrite_existing, error);
    HARMONYOS_CHECK(!error);

    ScopedCurrentPath scoped_cwd(cwd_dir);
    if (!scoped_cwd.valid()) {
        return;
    }

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(kFakeHdcName, list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    const auto* first = MaaToolkitHarmonyOSDeviceListAt(list, 0);
    check_device(first, kFreshDeviceName, "fake-alpha", kFakeHdcName);
    if (first) {
        const auto returned_path = MAA_NS::path(accessor(MaaToolkitHarmonyOSDeviceGetHdcPath, first));
        HARMONYOS_CHECK(returned_path.is_absolute());
    }
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_self_aliasing_hdc_path(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);

    // Passing a borrowed GetHdcPath() pointer from the same list back into
    // FindSpecified must copy it before clearing the backing buffer.
    const char* borrowed = MaaToolkitHarmonyOSDeviceGetHdcPath(MaaToolkitHarmonyOSDeviceListAt(list, 0));
    HARMONYOS_CHECK(borrowed != nullptr && *borrowed != '\0');
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(borrowed, list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_model_query_timeout_fallback(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    const auto root = sandbox.prepare_scenario("find_device");
    write_control_flag(root, "model-timeout-alpha");

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    const auto start = std::chrono::steady_clock::now();
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    const auto elapsed = std::chrono::steady_clock::now() - start;
    HARMONYOS_CHECK(elapsed < 8s);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    // fake-alpha times out on model query and falls back to its bare serial;
    // fake-beta still completes normally within the shared discovery budget.
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), "fake-alpha", "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_online_devices(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    sandbox.prepare_scenario("find_device");
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListAt(list, 2) == nullptr);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());

    // Reusing the same list handle must not duplicate entries.
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);

    // Switching to an empty target set must clear the previous entries.
    sandbox.prepare_scenario("auto_empty");
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);

    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_model_read_fallback(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    const auto root = sandbox.prepare_scenario("find_device");
    write_control_flag(root, "model-empty");

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    // A model query that keeps returning nothing must degrade to the bare serial.
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), "fake-alpha", "fake-alpha", fake_hdc.filename().string());
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), "fake-beta", "fake-beta", fake_hdc.filename().string());
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_cold_start_retries(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
    const auto fake = MAA_NS::path_to_utf8_string(fake_hdc);

    // 1) The very first `hdc list targets` of a cold server returns rc=0 with
    // empty stdout; one retry must recover the real target list.
    {
        const auto root = sandbox.prepare_scenario("find_device");
        write_control_flag(root, "list-empty-once");

        auto* list = MaaToolkitHarmonyOSDeviceListCreate();
        HARMONYOS_CHECK(list != nullptr);
        if (!list) {
            return;
        }
        HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
        HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
        check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", fake_hdc.filename().string());
        check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());
        MaaToolkitHarmonyOSDeviceListDestroy(list);
    }

    // 2) The first model query returning empty output must be rechecked once
    // instead of degrading straight to the bare serial.
    {
        const auto root = sandbox.prepare_scenario("find_device");
        write_control_flag(root, "model-empty-once");

        auto* list = MaaToolkitHarmonyOSDeviceListCreate();
        HARMONYOS_CHECK(list != nullptr);
        if (!list) {
            return;
        }
        HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFindSpecified(fake.c_str(), list));
        HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
        check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", fake_hdc.filename().string());
        check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", fake_hdc.filename().string());
        MaaToolkitHarmonyOSDeviceListDestroy(list);
    }
}

void test_auto_find_dedupes(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
#ifdef __APPLE__
    if (host_has_fixed_macos_hdc()) {
        std::cout << "[test_auto_find_dedupes] skipped: DevEco Studio hdc is installed\n";
        return;
    }
#endif

    sandbox.prepare_scenario("find_device");
    sandbox.prepare_auto_sdk(fake_hdc);
    sandbox.prepare_path_sdk(fake_hdc);

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    // Two working hdc copy candidates report the same two serials: aggregation
    // must keep both devices but de-duplicate each serial.
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFind(list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", kFakeHdcName);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", kFakeHdcName);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_auto_find_aggregates_distinct_serials(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
#ifdef __APPLE__
    if (host_has_fixed_macos_hdc()) {
        std::cout << "[test_auto_find_aggregates_distinct_serials] skipped: DevEco Studio hdc is installed\n";
        return;
    }
#endif

#ifndef _WIN32
    // Candidate 1 (OHOS_SDK_HOME fake hdc) lists alpha+beta; candidate 2 (a PATH
    // shell script) lists a different serial. A correct aggregate yields 3.
    sandbox.prepare_scenario("find_device");
    sandbox.prepare_auto_sdk(fake_hdc);
    sandbox.prepare_path_script();

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFind(list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 3);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", kFakeHdcName);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", kFakeHdcName);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 2), "Gamma Model (fake-gamma)", "fake-gamma", "hdc");
    MaaToolkitHarmonyOSDeviceListDestroy(list);
#else
    static_cast<void>(sandbox);
    static_cast<void>(fake_hdc);
#endif
}

void test_no_hdc_available(Sandbox& sandbox)
{
#ifdef __APPLE__
    if (host_has_fixed_macos_hdc()) {
        std::cout << "[test_no_hdc_available] skipped: DevEco Studio hdc is installed\n";
        return;
    }
#endif

    // All search locations (SDK env vars, PATH, HOME, LOCALAPPDATA, ProgramFiles)
    // point at empty sandbox dirs, so Find() must report "hdc unavailable".
    sandbox.isolate_search_paths();
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFind(list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

void test_auto_find_via_environment(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
#ifdef __APPLE__
    if (host_has_fixed_macos_hdc()) {
        std::cout << "[test_auto_find_via_environment] skipped: DevEco Studio hdc is installed\n";
        return;
    }
#endif

    sandbox.prepare_scenario("find_device");
    sandbox.prepare_auto_sdk(fake_hdc);

    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceFind(list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 2);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 0), kFreshDeviceName, "fake-alpha", kFakeHdcName);
    check_device(MaaToolkitHarmonyOSDeviceListAt(list, 1), kSecondDeviceName, "fake-beta", kFakeHdcName);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
}

int run(const std::filesystem::path& fake_hdc_arg)
{
    std::error_code error;
    const auto fake_hdc = std::filesystem::absolute(fake_hdc_arg, error);
    if (error || !std::filesystem::is_regular_file(fake_hdc)) {
        std::cerr << "fake hdc is not a regular file\n";
        return 2;
    }
    Sandbox sandbox;
    if (!sandbox.valid()) {
        return 1;
    }

    test_argument_validation(sandbox);
    test_missing_hdc_path(sandbox);
    test_no_online_device(sandbox, fake_hdc);
    test_list_targets_failure(sandbox, fake_hdc);
    test_list_targets_exit_empty_and_help(sandbox, fake_hdc);
    test_permission_denied_rejected(sandbox, fake_hdc);
    test_unauthorized_devices_filtered(sandbox, fake_hdc);
    test_large_output_no_deadlock(sandbox, fake_hdc);
    test_descendant_holds_stdout_times_out(sandbox, fake_hdc);
    test_bare_relative_hdc_path(sandbox, fake_hdc);
    test_self_aliasing_hdc_path(sandbox, fake_hdc);
    test_model_query_timeout_fallback(sandbox, fake_hdc);
    test_online_devices(sandbox, fake_hdc);
    test_model_read_fallback(sandbox, fake_hdc);
    test_cold_start_retries(sandbox, fake_hdc);
    test_no_hdc_available(sandbox);
    test_auto_find_dedupes(sandbox, fake_hdc);
    test_auto_find_aggregates_distinct_serials(sandbox, fake_hdc);
    test_auto_find_via_environment(sandbox, fake_hdc);

    if (harmonyos_test_failures == 0) {
        std::cout << "toolkit harmonyos discovery passed\n";
    }
    return harmonyos_test_failures == 0 ? 0 : 1;
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    if (argc != 2) {
        std::cerr << "usage: MaaHarmonyOSToolkitTesting <fake-hdc>\n";
        return 2;
    }
    return run(std::filesystem::path(argv[1]));
}
#else
int main(int argc, char** argv)
{
    if (argc != 2) {
        std::cerr << "usage: MaaHarmonyOSToolkitTesting <fake-hdc>\n";
        return 2;
    }
    return run(MAA_NS::path(MAA_NS::crt_to_utf8(argv[1])));
}
#endif
