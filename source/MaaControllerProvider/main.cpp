#include "Provider.h"

#include <array>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <string_view>

#include "MaaControlUnit/Win32ControlUnitAPI.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/SafeWindows.hpp"
#include "MaaUtils/ScopeLeave.hpp"

#include <bcrypt.h>

namespace
{
bool enable_child_sessions()
{
    const HMODULE wts = LoadLibraryExW(L"wtsapi32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!wts) {
        return false;
    }
    OnScopeLeave([&] { FreeLibrary(wts); });
    using Enable = BOOL(WINAPI*)(BOOL);
    const auto enable = reinterpret_cast<Enable>(GetProcAddress(wts, "WTSEnableChildSessions"));
    return enable && enable(TRUE);
}

std::string make_token()
{
    std::array<UCHAR, 32> bytes { };
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return { };
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string token;
    token.reserve(2 * bytes.size());
    for (auto byte : bytes) {
        token += hex[byte >> 4];
        token += hex[byte & 0x0f];
    }
    return token;
}

HANDLE open_ready_pipe(std::string_view path, std::string_view expected, DWORD session_id)
{
    DWORD target_id = 0;
    const auto [end, ec] = std::from_chars(expected.data(), expected.data() + expected.size(), target_id);
    if (ec != std::errc { } || end != expected.data() + expected.size() || target_id != session_id || target_id == 0
        || target_id == 0xffffffff || !path.starts_with(R"(\\.\pipe\)")) {
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(
        MaaNS::to_u16(path).c_str(),
        GENERIC_READ | GENERIC_WRITE,
        0,
        nullptr,
        OPEN_EXISTING,
        SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
        nullptr);
}

bool publish(HANDLE pipe, const std::string& descriptor)
{
    if (pipe == INVALID_HANDLE_VALUE) {
        return std::fprintf(stdout, "%s\n", descriptor.c_str()) > 0 && std::fflush(stdout) == 0;
    }
    DWORD written = 0;
    return descriptor.size() <= 4096 && WriteFile(pipe, descriptor.data(), static_cast<DWORD>(descriptor.size()), &written, nullptr)
           && written == descriptor.size();
}

bool detach_console()
{
    DWORD mode = 0;
    const bool console_out = GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
    const bool console_err = GetConsoleMode(GetStdHandle(STD_ERROR_HANDLE), &mode);
    FILE* sink = nullptr;
    // FreeConsole invalidates console handles still cached by the CRT. They can be reused by the readiness pipe.
    if ((console_out && freopen_s(&sink, "NUL", "w", stdout) != 0) || (console_err && freopen_s(&sink, "NUL", "w", stderr) != 0)) {
        return false;
    }
    FreeConsole();
    return true;
}

std::optional<int> wait_for_desktop(MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit, const std::function<bool()>& stopped)
{
    // A reconnected RDP session can be active before ScreenDC can read its first frame.
    const auto deadline = GetTickCount64() + 30000;
    while (!unit.connect() || !maa_provider::can_capture_desktop(unit)) {
        if (stopped()) {
            return EXIT_SUCCESS;
        }
        if (GetTickCount64() >= deadline) {
            std::fputs("Timed out waiting for a capturable Windows desktop.\n", stderr);
            return EXIT_FAILURE;
        }
        Sleep(100);
    }
    return std::nullopt;
}

int run(int argc, char** argv)
{
    if (argc == 2 && std::string_view(argv[1]) == "--enable-child-sessions") {
        return enable_child_sessions() ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    DWORD session_id = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session_id)) {
        return EXIT_FAILURE;
    }
    const bool use_ready_pipe = argc == 4 && std::string_view(argv[1]) == "--ready-pipe";
    if (argc != 1 && !use_ready_pipe) {
        return EXIT_FAILURE;
    }
    const HANDLE pipe = use_ready_pipe ? open_ready_pipe(argv[2], argv[3], session_id) : INVALID_HANDLE_VALUE;
    if (use_ready_pipe && pipe == INVALID_HANDLE_VALUE) {
        std::fputs("Could not open the launcher's readiness pipe in the requested Windows session.\n", stderr);
        return EXIT_FAILURE;
    }
    OnScopeLeave([&] {
        if (pipe == INVALID_HANDLE_VALUE) {
            return;
        }
        CloseHandle(pipe);
    });
    // Task Scheduler starts console applications interactively. Keep the child desktop visible to capture.
    if (pipe != INVALID_HANDLE_VALUE && !detach_console()) {
        return EXIT_FAILURE;
    }

    std::unique_ptr<MAA_CTRL_UNIT_NS::Win32ControlUnitAPI, decltype(&MaaWin32ControlUnitDestroy)> unit(
        MaaWin32ControlUnitCreate(nullptr, MaaWin32ScreencapMethod_ScreenDC, MaaWin32InputMethod_Seize, MaaWin32InputMethod_Seize),
        MaaWin32ControlUnitDestroy);
    const auto token = make_token();
    wchar_t computer[MAX_COMPUTERNAME_LENGTH + 1] { };
    DWORD size = ARRAYSIZE(computer);
    if (!unit || token.empty() || !GetComputerNameW(computer, &size)) {
        std::fputs("Could not initialize the controller provider.\n", stderr);
        return EXIT_FAILURE;
    }
    std::function<bool()> stopped;
    if (pipe != INVALID_HANDLE_VALUE) {
        stopped = [pipe] {
            DWORD available = 0;
            return !PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) || available != 0;
        };
    }
    auto transport = std::make_unique<maa_provider::ProviderListener>(stopped);
    const auto endpoint = transport->listen();
    if (endpoint.empty()) {
        return EXIT_FAILURE;
    }
    if (const auto status = use_ready_pipe ? wait_for_desktop(*unit, stopped) : std::nullopt) {
        return *status;
    }
    const auto uuid = "win32:" + MaaNS::from_u16({ computer, size }) + ":" + std::to_string(session_id);
    if (!publish(pipe, json::value { { "endpoint", endpoint }, { "token", token } }.dumps())) {
        return stopped && stopped() ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    return maa_provider::serve(std::move(transport), *unit, token, uuid, stopped) ? EXIT_SUCCESS : EXIT_FAILURE;
}
} // namespace

int main(int argc, char** argv)
{
    // MaaUtils logs via std::cout. Reserve the C stdout stream solely for the connection credential.
    std::cout.rdbuf(std::cerr.rdbuf());
    try {
        return run(argc, argv);
    }
    catch (const std::exception&) {
        std::fputs("The controller provider could not complete the operation.\n", stderr);
        return EXIT_FAILURE;
    }
}
