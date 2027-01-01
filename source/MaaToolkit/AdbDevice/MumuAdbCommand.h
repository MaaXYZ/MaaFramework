#pragma once

#if defined(_WIN32)

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "MaaUtils/SafeWindows.hpp"

namespace mumu_adb
{
namespace detail
{
class Handle
{
public:
    explicit Handle(HANDLE handle = nullptr)
        : handle_(handle)
    {
    }

    ~Handle() { reset(); }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    HANDLE get() const { return handle_; }

    bool valid() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

    void reset()
    {
        if (valid()) {
            CloseHandle(handle_);
        }
        handle_ = nullptr;
    }

private:
    HANDLE handle_;
};

class RestrictedInheritance
{
public:
    RestrictedInheritance() = default;
    RestrictedInheritance(const RestrictedInheritance&) = delete;
    RestrictedInheritance& operator=(const RestrictedInheritance&) = delete;

    ~RestrictedInheritance()
    {
        if (initialized_) {
            DeleteProcThreadAttributeList(list_);
        }
        if (list_) {
            HeapFree(GetProcessHeap(), 0, list_);
        }
    }

    bool initialize(std::array<HANDLE, 2>& handles)
    {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        if (!size) {
            return false;
        }
        list_ = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(), 0, size));
        if (!list_ || !InitializeProcThreadAttributeList(list_, 1, 0, &size)) {
            return false;
        }
        initialized_ = true;
        return UpdateProcThreadAttribute(
            list_,
            0,
            PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
            handles.data(),
            sizeof(HANDLE) * handles.size(),
            nullptr,
            nullptr);
    }

    LPPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

private:
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
    bool initialized_ = false;
};

class Child
{
public:
    explicit Child(HANDLE process)
        : process_(process)
    {
    }

    ~Child()
    {
        if (WaitForSingleObject(process_.get(), 0) == WAIT_TIMEOUT) {
            // This is only the dedicated manager command we just created,
            // never an existing emulator process.
            TerminateProcess(process_.get(), 1);
            WaitForSingleObject(process_.get(), 1000);
        }
    }

    HANDLE get() const { return process_.get(); }

private:
    Handle process_;
};

using Clock = std::chrono::steady_clock;

inline DWORD remaining_ms(Clock::time_point deadline)
{
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return remaining <= 0 ? 0 : static_cast<DWORD>(std::min<decltype(remaining)>(remaining, INFINITE - 1));
}

inline bool pipe_eof(DWORD error)
{
    return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF;
}

inline std::optional<std::string> read_stdout(HANDLE pipe, HANDLE event, Clock::time_point deadline)
{
    constexpr size_t kMaxOutput = 4 * 1024 * 1024;
    std::array<char, 16 * 1024> buffer;
    std::string output;
    while (Clock::now() < deadline) {
        if (!ResetEvent(event)) {
            return std::nullopt;
        }
        OVERLAPPED overlapped {};
        overlapped.hEvent = event;
        DWORD count = 0;
        if (!ReadFile(pipe, buffer.data(), static_cast<DWORD>(buffer.size()), nullptr, &overlapped)) {
            const auto error = GetLastError();
            if (pipe_eof(error)) {
                return output;
            }
            if (error != ERROR_IO_PENDING) {
                return std::nullopt;
            }
            if (WaitForSingleObject(event, remaining_ms(deadline)) != WAIT_OBJECT_0) {
                // Cancellation is asynchronous; reap before the stack buffer
                // and OVERLAPPED are released, even if cancellation races EOF.
                CancelIoEx(pipe, &overlapped);
                GetOverlappedResult(pipe, &overlapped, &count, TRUE);
                return std::nullopt;
            }
        }
        if (!GetOverlappedResult(pipe, &overlapped, &count, FALSE)) {
            const auto error = GetLastError();
            if (pipe_eof(error)) {
                return output;
            }
            if (error == ERROR_IO_PENDING || error == ERROR_IO_INCOMPLETE) {
                CancelIoEx(pipe, &overlapped);
                GetOverlappedResult(pipe, &overlapped, &count, TRUE);
            }
            return std::nullopt;
        }
        if (count == 0) {
            continue;
        }
        if (count > kMaxOutput - output.size()) {
            return std::nullopt;
        }
        output.append(buffer.data(), count);
    }
    return std::nullopt;
}
} // namespace detail

// Only used for the added, short MuMuManager query. Unlike the existing
// ChildPipeIOStream Windows implementation, stdout reads and process exit
// share a finite deadline; an incomplete/unsuccessful response is discarded.
// args is a fixed, already-quoted argument tail, not user-supplied shell text.
inline std::optional<std::string>
    run_bounded_command(const std::filesystem::path& exec, std::wstring_view args, std::chrono::milliseconds timeout)
{
    using namespace detail;
    if (timeout <= std::chrono::milliseconds::zero()) {
        return std::nullopt;
    }
    const auto deadline = Clock::now() + timeout;
    static std::atomic_uint64_t sequence = 0;
    const std::wstring pipe_name = L"\\\\.\\pipe\\MaaToolkit-MuMuAdb-" + std::to_wstring(GetCurrentProcessId()) + L"-"
                                   + std::to_wstring(sequence.fetch_add(1, std::memory_order_relaxed));
    SECURITY_ATTRIBUTES noninherited { sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE };
    SECURITY_ATTRIBUTES inherited { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
    Handle read_pipe(CreateNamedPipeW(
        pipe_name.c_str(),
        PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        64 * 1024,
        64 * 1024,
        0,
        &noninherited));
    if (!read_pipe.valid()) {
        return std::nullopt;
    }
    Handle write_pipe(CreateFileW(pipe_name.c_str(), GENERIC_WRITE, 0, &inherited, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    Handle null_device(CreateFileW(
        L"NUL",
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &inherited,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!write_pipe.valid() || !event.valid() || !null_device.valid()) {
        return std::nullopt;
    }

    std::array<HANDLE, 2> inherited_handles { write_pipe.get(), null_device.get() };
    RestrictedInheritance attributes;
    if (!attributes.initialize(inherited_handles)) {
        return std::nullopt;
    }
    STARTUPINFOEXW startup {};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = null_device.get();
    startup.StartupInfo.hStdOutput = write_pipe.get();
    startup.StartupInfo.hStdError = null_device.get();
    startup.lpAttributeList = attributes.get();

    std::wstring command_line = L"\"" + exec.native() + L"\" ";
    command_line.append(args);
    const auto directory = exec.parent_path();
    PROCESS_INFORMATION process {};
    if (Clock::now() >= deadline
        || !CreateProcessW(
            exec.c_str(),
            command_line.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
            nullptr,
            directory.empty() ? nullptr : directory.c_str(),
            &startup.StartupInfo,
            &process)) {
        return std::nullopt;
    }
    Child child(process.hProcess);
    Handle thread(process.hThread);
    thread.reset();
    write_pipe.reset();
    null_device.reset();

    auto output = read_stdout(read_pipe.get(), event.get(), deadline);
    if (!output || WaitForSingleObject(child.get(), remaining_ms(deadline)) != WAIT_OBJECT_0) {
        return std::nullopt;
    }
    DWORD exit_code = 0;
    if (!GetExitCodeProcess(child.get(), &exit_code) || exit_code != 0) {
        return std::nullopt;
    }
    return output;
}
} // namespace mumu_adb

#endif
