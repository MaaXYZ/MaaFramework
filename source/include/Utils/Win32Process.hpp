#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "MaaUtils/Logger.h"
#include "MaaUtils/SafeWindows.hpp"
#include "MaaUtils/ScopeLeave.hpp"

#include <tlhelp32.h>

namespace maa::win32
{
inline bool stop_processes_by_name(std::wstring_view name, std::optional<DWORD> session = std::nullopt)
{
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        LogError << "CreateToolhelp32Snapshot failed" << GetLastError();
        return false;
    }
    OnScopeLeave([&] { CloseHandle(snapshot); });
    PROCESSENTRY32W entry { sizeof(entry) };
    if (!Process32FirstW(snapshot, &entry)) {
        LogError << "Process32FirstW failed" << GetLastError();
        return false;
    }

    bool stopped = false;
    do {
        const DWORD pid = entry.th32ProcessID;
        if (name != entry.szExeFile || (session && pid == GetCurrentProcessId())) {
            continue;
        }
        const HANDLE process = OpenProcess(PROCESS_TERMINATE | (session ? PROCESS_QUERY_LIMITED_INFORMATION : 0), FALSE, pid);
        if (!process) {
            if (!session) {
                LogError << "OpenProcess failed" << VAR(pid) << GetLastError();
            }
            continue;
        }
        OnScopeLeave([&] { CloseHandle(process); });
        if (session) {
            // Pin the process before checking its session and executable. The snapshot PID may have been reused.
            DWORD actual = 0;
            std::wstring image(32768, L'\0');
            DWORD length = static_cast<DWORD>(image.size());
            if (!ProcessIdToSessionId(pid, &actual) || actual != *session
                || !QueryFullProcessImageNameW(process, 0, image.data(), &length)) {
                continue;
            }
            const std::wstring_view path(image.data(), length);
            if (path.substr(path.find_last_of(L'\\') + 1) != name) {
                continue;
            }
        }
        if (TerminateProcess(process, 0)) {
            LogInfo << "Stopped process" << VAR(pid);
            stopped = true;
        }
        else {
            LogError << "TerminateProcess failed" << VAR(pid) << GetLastError();
        }
    } while (Process32NextW(snapshot, &entry));
    return stopped;
}
} // namespace maa::win32
