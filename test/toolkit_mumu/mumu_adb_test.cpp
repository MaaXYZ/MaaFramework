#include "AdbDevice/MumuAdbCommand.h"
#include "AdbDevice/MumuAdbEndpoint.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace std::chrono_literals;
using mumu_adb::MumuInfo;
using Expected = std::vector<std::pair<std::string, std::string>>;

namespace
{
Expected resolve_cases(const char* raw_info, const char* raw_adb)
{
    const auto info = json::parse(raw_info);
    if (!info) {
        return {};
    }
    std::vector<MumuInfo> instances;
    if (info->is<MumuInfo>()) {
        instances.emplace_back(info->as<MumuInfo>());
    }
    else if (info->is_object()) {
        for (const auto& [index, value] : info->as_object()) {
            if (value.is<MumuInfo>()) {
                instances.emplace_back(value.as<MumuInfo>());
            }
        }
    }
    const auto adb = json::parse(raw_adb).value_or(json::value {});
    const bool raw_single = mumu_adb::is_single_raw_instance(*info);
    const bool indexed = mumu_adb::is_indexed_response(adb);
    Expected actual;
    for (const auto& instance : instances) {
        auto endpoint = mumu_adb::resolve_endpoint(instance, adb, raw_single, indexed);
        if (endpoint) {
            actual.emplace_back(instance.index, endpoint->adb_host + ":" + std::to_string(endpoint->adb_port));
        }
    }
    std::ranges::sort(actual);
    return actual;
}

struct Case
{
    const char* name;
    const char* info;
    const char* adb;
    Expected expected;
};

int test_endpoints()
{
    const std::vector<Case> cases {
        { "bridge_and_stopped",
          R"({"0":{"index":"0","name":"Example","adb_host_ip":"192.0.2.66","adb_port":16384},"4":{"index":"4","name":"Stopped","adb_host_ip":"192.0.2.67","adb_port":16512}})",
          R"({"0":{"adb_host":"192.0.2.66","adb_port":5555},"4":{"errcode":-201,"errmsg":"vm not running"}})",
          { { "0", "192.0.2.66:5555" } } },
        { "nat",
          R"({"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384})",
          R"({"0":{"adb_host":"127.0.0.1","adb_port":16384}})",
          { { "0", "127.0.0.1:16384" } } },
        { "multi_index",
          R"({"0":{"index":"0","name":"Example","adb_host_ip":"192.0.2.66","adb_port":16384},"4":{"index":"4","name":"Example2","adb_host_ip":"127.0.0.1","adb_port":16512}})",
          R"({"0":{"adb_host":"192.0.2.66","adb_port":5555},"4":{"adb_host":"127.0.0.1","adb_port":16512}})",
          { { "0", "192.0.2.66:5555" }, { "4", "127.0.0.1:16512" } } },
        { "legacy_unavailable",
          R"({"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384})",
          "Not JSON",
          { { "0", "127.0.0.1:16384" } } },
        { "legacy_flat",
          R"({"index":"1","name":"Example"})",
          R"({"adb_host":"192.0.2.70","adb_port":5555})",
          { { "1", "192.0.2.70:5555" } } },
        { "multi_flat_not_reassigned",
          R"({"0":{"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384},"4":{"index":"4","name":"Example2","adb_host_ip":"127.0.0.1","adb_port":16512}})",
          R"({"adb_host":"192.0.2.66","adb_port":5555})",
          { { "0", "127.0.0.1:16384" }, { "4", "127.0.0.1:16512" } } },
        { "zero_port",
          R"({"index":"0","name":"Example","adb_host_ip":"192.0.2.66","adb_port":16384})",
          R"({"0":{"adb_host":"192.0.2.66","adb_port":0}})",
          {} },
        { "out_of_range",
          R"({"index":"0","name":"Example","adb_host_ip":"192.0.2.66","adb_port":16384})",
          R"({"0":{"adb_host":"192.0.2.66","adb_port":65536}})",
          {} },
        { "empty_indexed_no_stale_fallback", R"({"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384})", R"({})", {} },
        { "invalid_info", "not JSON", R"({"0":{"adb_host":"192.0.2.66","adb_port":5555}})", {} },
        { "missing_index_no_stale_fallback",
          R"({"0":{"index":"0","name":"Example","adb_host_ip":"192.0.2.66","adb_port":16384},"4":{"index":"4","name":"Stopped","adb_host_ip":"127.0.0.1","adb_port":16512}})",
          R"({"0":{"adb_host":"192.0.2.66","adb_port":5555}})",
          { { "0", "192.0.2.66:5555" } } },
        { "malformed_raw_multi_no_flat_reassign",
          R"({"0":{"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384},"4":{"name":"Malformed"}})",
          R"({"adb_host":"192.0.2.66","adb_port":5555})",
          { { "0", "127.0.0.1:16384" } } },
        { "actual_raw_single_indexed_allows_flat",
          R"({"0":{"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384}})",
          R"({"adb_host":"192.0.2.66","adb_port":5555})",
          { { "0", "192.0.2.66:5555" } } },
        { "global_legacy_error_falls_back",
          R"({"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384})",
          R"({"errcode":1,"errmsg":"unsupported"})",
          { { "0", "127.0.0.1:16384" } } },
        { "malformed_index_value_no_stale_fallback",
          R"({"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384})",
          R"({"0":null})",
          {} },
        { "empty_host_no_stale_fallback",
          R"({"index":"0","name":"Example","adb_host_ip":"127.0.0.1","adb_port":16384})",
          R"({"0":{"adb_host":"","adb_port":5555}})",
          {} },
    };
    int failed = 0;
    for (const auto& c : cases) {
        const bool passed = resolve_cases(c.info, c.adb) == c.expected;
        std::cout << (passed ? "PASS " : "FAIL ") << c.name << '\n';
        failed += !passed;
    }
    std::cout << cases.size() - failed << "/" << cases.size() << " endpoint cases passed\n";
    return failed;
}

bool write_stdout(std::string_view text)
{
    DWORD count = 0;
    return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text.data(), static_cast<DWORD>(text.size()), &count, nullptr)
           && count == text.size();
}

std::filesystem::path self_path()
{
    std::wstring path(32768, L'\0');
    const DWORD count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    path.resize(count);
    return path;
}

int run_child(std::wstring_view mode, const std::filesystem::path& pid_file)
{
    if (!pid_file.empty()) {
        std::ofstream file(pid_file);
        file << GetCurrentProcessId();
    }
    if (mode == L"ok") {
        return write_stdout(R"({"adb_host":"192.0.2.66","adb_port":5555})") ? 0 : 1;
    }
    if (mode == L"nonzero") {
        write_stdout("{}");
        return 2;
    }
    if (mode == L"large") {
        return write_stdout(std::string(256 * 1024, 'x')) ? 0 : 1;
    }
    if (mode == L"partial") {
        write_stdout(R"({"0":)");
    }
    else if (mode == L"eof_hang") {
        CloseHandle(GetStdHandle(STD_OUTPUT_HANDLE));
    }
    else if (mode == L"continuous") {
        for (int i = 0; i < 1000; ++i) {
            if (!write_stdout(std::string(1024, 'x'))) {
                return 1;
            }
            Sleep(10);
        }
        return 0;
    }
    else if (mode == L"descendant") {
        // An inherited writer outlives the direct child, so EOF is delayed.
        // The descendant has its own short, deterministic lifetime.
        const auto exec = self_path();
        std::wstring cmd = L"\"" + exec.native() + L"\" --child short_hold";
        STARTUPINFOW si {};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi {};
        if (!CreateProcessW(exec.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            return 1;
        }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return 0;
    }
    else if (mode == L"short_hold") {
        Sleep(2400);
        return 0;
    }
    Sleep(10000);
    return 0;
}

bool process_has_exited(DWORD pid)
{
    if (!pid) {
        return false;
    }
    HANDLE handle = OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (!handle) {
        return GetLastError() == ERROR_INVALID_PARAMETER;
    }
    const bool exited = WaitForSingleObject(handle, 0) == WAIT_OBJECT_0;
    CloseHandle(handle);
    return exited;
}

int test_process()
{
    const auto exec = self_path();
    int failed = 0;
    auto check = [&failed](const char* name, bool passed) {
        std::cout << (passed ? "PASS " : "FAIL ") << name << '\n';
        failed += !passed;
    };
    // Warm the process creation success/error paths before measuring steady
    // handle counts; Windows can retain one-time loader/runtime state.
    check("warmup_success", mumu_adb::run_bounded_command(exec, L"--child ok", 3s).has_value());
    check("warmup_launch_failure", !mumu_adb::run_bounded_command(exec.parent_path() / L"absent-test-executable.exe", L"", 1s));
    DWORD before = 0;
    check("handle_count_available", GetProcessHandleCount(GetCurrentProcess(), &before) != FALSE);

    const auto ok = mumu_adb::run_bounded_command(exec, L"--child ok", 3s);
    check("real_stdout", ok && *ok == R"({"adb_host":"192.0.2.66","adb_port":5555})");
    const auto large = mumu_adb::run_bounded_command(exec, L"--child large", 3s);
    check("complete_output_beyond_pipe_buffer", large && *large == std::string(256 * 1024, 'x'));
    check("nonzero_exit_rejected", !mumu_adb::run_bounded_command(exec, L"--child nonzero", 3s));
    check("zero_deadline", !mumu_adb::run_bounded_command(exec, L"--child ok", 0ms));
    check("missing_executable", !mumu_adb::run_bounded_command(exec.parent_path() / L"absent-test-executable.exe", L"", 1s));

    for (const auto& [name, mode] : std::vector<std::pair<const char*, std::wstring>> { { "silent_timeout", L"silent" },
                                                                                        { "partial_timeout", L"partial" },
                                                                                        { "eof_then_hang", L"eof_hang" },
                                                                                        { "continuous_timeout", L"continuous" },
                                                                                        { "inherited_writer_timeout", L"descendant" } }) {
        auto pid_file = std::filesystem::temp_directory_path()
                        / (L"MaaToolkitMuMuTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + mode + L".pid");
        std::error_code error;
        std::filesystem::remove(pid_file, error);
        const std::wstring args = L"--child " + mode + L" \"" + pid_file.native() + L"\"";
        const auto start = std::chrono::steady_clock::now();
        const auto result = mumu_adb::run_bounded_command(exec, args, 800ms);
        const auto elapsed = std::chrono::steady_clock::now() - start;
        DWORD pid = 0;
        std::ifstream(pid_file) >> pid;
        const bool exited = process_has_exited(pid);
        std::filesystem::remove(pid_file, error);
        check(name, !result && elapsed >= 600ms && elapsed < 2200ms && exited);
        std::cout << "  elapsed " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
                  << " ms; direct child exited: " << exited << '\n';
    }
    // The test-only descendant exits on its own; no arbitrary process-tree kill.
    Sleep(2400);
    DWORD after = 0;
    GetProcessHandleCount(GetCurrentProcess(), &after);
    check("handles_reclaimed", after == before && before != 0);
    std::cout << "  handles before/after: " << before << "/" << after << '\n';
    return failed;
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 3 && std::wstring_view(argv[1]) == L"--child") {
        return run_child(argv[2], argc >= 4 ? std::filesystem::path(argv[3]) : std::filesystem::path());
    }
    const int failures = test_endpoints() + test_process();
    return failures ? 1 : 0;
}
