// Offline discovery tests for the MaaToolkit HarmonyOS device API.
//
// Every scenario drives the real MaaToolkit C API through MaaHarmonyOSFakeHdc;
// the test process flips MAA_FAKE_HDC_SCENARIO / MAA_FAKE_HDC_ROOT before each
// phase, so the hdc child processes spawned by the library see the requested
// fake behaviour.

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <MaaToolkit/MaaToolkitAPI.h>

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
// cases instead of producing a false red (matching the Windows handling).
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

// The fake hdc is copied into sandbox dirs on Windows, where the DLLs only load
// if their build directory stays on PATH. CMake passes it via
// MAA_TOOLKIT_TEST_DLL_PATH (that directory contains no `hdc` executable, so
// keeping it on PATH cannot leak a discovery candidate).
std::string with_fake_hdc_dll_path(std::string path)
{
    const std::string dll_dir = environment("MAA_TOOLKIT_TEST_DLL_PATH");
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
    // UTF-8 <-> UTF-16 round trip consistently with environment().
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

class Sandbox
{
public:
    Sandbox()
    {
        previous_scenario_ = environment("MAA_FAKE_HDC_SCENARIO");
        previous_root_ = environment("MAA_FAKE_HDC_ROOT");
        previous_ohos_sdk_home_ = environment("OHOS_SDK_HOME");
        previous_deveco_sdk_home_ = environment("DEVECO_SDK_HOME");
        previous_harmonyos_sdk_home_ = environment("HARMONYOS_SDK_HOME");
        previous_hdc_home_ = environment("HDC_HOME");
        previous_home_ = environment("HOME");
        previous_path_ = environment("PATH");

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

    // Neutralizes every search location except the sandbox itself: SDK env vars
    // point at a nonexistent directory, HOME (POSIX) and PATH at empty dirs.
    void isolate_search_paths()
    {
        std::error_code error;
        const auto empty_sdk = base_ / "empty-sdk";
        const auto empty_home = base_ / "empty-home";
        const auto empty_path = base_ / "empty-path";
        std::filesystem::create_directories(empty_home, error);
        std::filesystem::create_directories(empty_path, error);
        HARMONYOS_CHECK(!error);
        const std::string empty_sdk_text = MAA_NS::path_to_utf8_string(empty_sdk);
        set_environment("OHOS_SDK_HOME", empty_sdk_text);
        set_environment("DEVECO_SDK_HOME", empty_sdk_text);
        set_environment("HARMONYOS_SDK_HOME", empty_sdk_text);
        set_environment("HDC_HOME", empty_sdk_text);
        set_environment("PATH", with_fake_hdc_dll_path(MAA_NS::path_to_utf8_string(empty_path)));
        set_environment("HOME", MAA_NS::path_to_utf8_string(empty_home));
    }

    void restore_environment()
    {
        apply_optional("MAA_FAKE_HDC_SCENARIO", previous_scenario_);
        apply_optional("MAA_FAKE_HDC_ROOT", previous_root_);
        apply_optional("OHOS_SDK_HOME", previous_ohos_sdk_home_);
        apply_optional("DEVECO_SDK_HOME", previous_deveco_sdk_home_);
        apply_optional("HARMONYOS_SDK_HOME", previous_harmonyos_sdk_home_);
        apply_optional("HDC_HOME", previous_hdc_home_);
        apply_optional("HOME", previous_home_);
        apply_optional("PATH", previous_path_);
    }

private:
    static void apply_optional(const char* name, const std::optional<std::string>& value)
    {
        if (value) {
            set_environment(name, *value);
        }
        else {
            unset_environment(name);
        }
    }

    std::filesystem::path base_;
    bool valid_ = false;
    std::optional<std::string> previous_scenario_;
    std::optional<std::string> previous_root_;
    std::optional<std::string> previous_ohos_sdk_home_;
    std::optional<std::string> previous_deveco_sdk_home_;
    std::optional<std::string> previous_harmonyos_sdk_home_;
    std::optional<std::string> previous_hdc_home_;
    std::optional<std::string> previous_home_;
    std::optional<std::string> previous_path_;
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
    return value ? std::string(value) : std::string {};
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
    const auto root = sandbox.prepare_scenario("auto_empty");
    std::ignore = root;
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
        std::cout << "[" << "test_auto_find_dedupes" << "] skipped: DevEco Studio hdc is installed\n";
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
        std::cout << "[" << "test_auto_find_aggregates_distinct_serials" << "] skipped: DevEco Studio hdc is installed\n";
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
        std::cout << "[" << "test_no_hdc_available" << "] skipped: DevEco Studio hdc is installed\n";
        return;
    }
#endif

#ifndef _WIN32
    // All search locations (SDK env vars, PATH, HOME) point at empty sandbox
    // dirs, so Find() must report "hdc unavailable" rather than an empty list.
    sandbox.isolate_search_paths();
    auto* list = MaaToolkitHarmonyOSDeviceListCreate();
    HARMONYOS_CHECK(list != nullptr);
    if (!list) {
        return;
    }
    HARMONYOS_CHECK(!MaaToolkitHarmonyOSDeviceFind(list));
    HARMONYOS_CHECK(MaaToolkitHarmonyOSDeviceListSize(list) == 0);
    MaaToolkitHarmonyOSDeviceListDestroy(list);
#else
    // The Windows finder also probes %LOCALAPPDATA% / %ProgramFiles% SDK
    // locations that this test cannot neutralize; the negative case is POSIX-only.
    static_cast<void>(sandbox);
#endif
}

void test_auto_find_via_environment(Sandbox& sandbox, const std::filesystem::path& fake_hdc)
{
#ifdef __APPLE__
    if (host_has_fixed_macos_hdc()) {
        std::cout << "[" << "test_auto_find_via_environment" << "] skipped: DevEco Studio hdc is installed\n";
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
