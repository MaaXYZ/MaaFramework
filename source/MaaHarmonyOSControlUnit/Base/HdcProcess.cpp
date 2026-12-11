#include "HdcProcess.h"

#include <exception>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <algorithm>
#include <array>
#include <atomic>
#include <string_view>

#include "MaaUtils/Encoding.h"
#include "MaaUtils/SafeWindows.hpp"
#endif

#include "MaaUtils/IOStream/BoostIO.hpp"
#include "MaaUtils/IOStream/ChildPipeIOStream.h"
#include "MaaUtils/Logger.h"

#include "HdcOutput.h"

MAA_CTRL_UNIT_NS_BEGIN

#ifdef _WIN32
namespace
{

class UniqueHandle
{
public:
    UniqueHandle() = default;

    explicit UniqueHandle(HANDLE handle)
        : handle_(handle)
    {
    }

    ~UniqueHandle() { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept
        : handle_(other.release())
    {
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept
    {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    HANDLE get() const { return handle_; }

    bool valid() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

    void reset(HANDLE handle = nullptr)
    {
        if (valid()) {
            CloseHandle(handle_);
        }
        handle_ = handle;
    }

private:
    HANDLE release() { return std::exchange(handle_, nullptr); }

private:
    HANDLE handle_ = nullptr;
};

class ProcThreadAttributeList
{
public:
    ~ProcThreadAttributeList()
    {
        if (initialized_) {
            DeleteProcThreadAttributeList(list_);
        }
        if (list_) {
            HeapFree(GetProcessHeap(), 0, list_);
        }
    }

    bool initialize(HANDLE* handles, DWORD handle_count)
    {
        SIZE_T size = 0;
        (void)InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        if (size == 0) {
            const DWORD error = GetLastError();
            LogError << "failed to size hdc process attribute list" << VAR(error);
            return false;
        }

        list_ = static_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(HeapAlloc(GetProcessHeap(), 0, size));
        if (!list_) {
            const DWORD error = GetLastError();
            LogError << "failed to allocate hdc process attribute list" << VAR(error);
            return false;
        }
        if (!InitializeProcThreadAttributeList(list_, 1, 0, &size)) {
            const DWORD error = GetLastError();
            LogError << "failed to initialize hdc process attribute list" << VAR(error);
            return false;
        }
        initialized_ = true;

        if (!UpdateProcThreadAttribute(
                list_,
                0,
                PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                handles,
                static_cast<SIZE_T>(handle_count) * sizeof(HANDLE),
                nullptr,
                nullptr)) {
            const DWORD error = GetLastError();
            LogError << "failed to restrict hdc inherited handles" << VAR(error);
            return false;
        }
        return true;
    }

    LPPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

private:
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
    bool initialized_ = false;
};

enum class WaitStatus
{
    signaled,
    timed_out,
    failed,
};

class WindowsDeadline
{
public:
    explicit WindowsDeadline(std::chrono::milliseconds timeout)
        : start_(std::chrono::steady_clock::now())
        , timeout_(timeout)
    {
    }

    WaitStatus wait_for_handle(HANDLE handle) const
    {
        while (true) {
            const DWORD result = WaitForSingleObject(handle, remaining());
            if (result == WAIT_OBJECT_0) {
                return WaitStatus::signaled;
            }
            if (result == WAIT_TIMEOUT) {
                if (expired()) {
                    return WaitStatus::timed_out;
                }
                // A finite duration can exceed the DWORD wait range. Continue with
                // the remaining budget instead of truncating it to INFINITE.
                continue;
            }

            const DWORD error = GetLastError();
            LogError << "failed to wait for hdc process or stdout" << VAR(result) << VAR(error);
            return WaitStatus::failed;
        }
    }

private:
    DWORD remaining() const
    {
        if (timeout_ == std::chrono::milliseconds::max()) {
            return INFINITE;
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start_);
        if (elapsed >= timeout_) {
            return 0;
        }
        const auto remaining = timeout_ - elapsed;
        using Rep = std::chrono::milliseconds::rep;
        const auto capped = std::min<Rep>(remaining.count(), static_cast<Rep>(INFINITE - 1));
        return static_cast<DWORD>(capped);
    }

    bool expired() const { return timeout_ != std::chrono::milliseconds::max() && std::chrono::steady_clock::now() - start_ >= timeout_; }

private:
    std::chrono::steady_clock::time_point start_;
    std::chrono::milliseconds timeout_;
};

class ChildProcess
{
public:
    ChildProcess(HANDLE process, HANDLE thread)
        : process_(process)
        , thread_(thread)
    {
    }

    ~ChildProcess() { terminate_if_running(); }

    HANDLE get() const { return process_.get(); }

private:
    void terminate_if_running()
    {
        const DWORD state = WaitForSingleObject(process_.get(), 0);
        if (state == WAIT_OBJECT_0) {
            return;
        }
        if (state != WAIT_TIMEOUT) {
            const DWORD error = GetLastError();
            LogWarn << "failed to query hdc before cleanup" << VAR(state) << VAR(error);
            return;
        }
        if (!TerminateProcess(process_.get(), 1)) {
            const DWORD error = GetLastError();
            if (WaitForSingleObject(process_.get(), 0) != WAIT_OBJECT_0) {
                LogWarn << "failed to terminate hdc" << VAR(error);
                return;
            }
            return;
        }

        constexpr DWORD kTerminationWaitMs = 1000;
        const DWORD result = WaitForSingleObject(process_.get(), kTerminationWaitMs);
        if (result != WAIT_OBJECT_0) {
            const DWORD error = result == WAIT_FAILED ? GetLastError() : ERROR_SUCCESS;
            LogWarn << "timed-out hdc did not exit promptly" << VAR(result) << VAR(error);
        }
    }

private:
    UniqueHandle process_;
    UniqueHandle thread_;
};

enum class ReadStatus
{
    eof,
    timed_out,
    failed,
};

class WindowsPipeReader
{
public:
    WindowsPipeReader(UniqueHandle pipe, UniqueHandle event)
        : pipe_(std::move(pipe))
        , event_(std::move(event))
    {
    }

    ~WindowsPipeReader() { cancel_pending_read(); }

    ReadStatus read_all(const WindowsDeadline& deadline, std::string& output)
    {
        std::string received;

        while (true) {
            if (!ResetEvent(event_.get())) {
                const DWORD error = GetLastError();
                LogError << "failed to reset hdc stdout event" << VAR(error);
                return ReadStatus::failed;
            }
            overlapped_ = { };
            overlapped_.hEvent = event_.get();

            const BOOL read_started = ReadFile(pipe_.get(), buffer_.data(), static_cast<DWORD>(buffer_.size()), nullptr, &overlapped_);
            if (!read_started) {
                const DWORD error = GetLastError();
                if (is_eof(error)) {
                    output = std::move(received);
                    return ReadStatus::eof;
                }
                if (error != ERROR_IO_PENDING) {
                    LogError << "failed to read hdc stdout" << VAR(error);
                    return ReadStatus::failed;
                }
                pending_ = true;

                const WaitStatus wait_status = deadline.wait_for_handle(event_.get());
                if (wait_status == WaitStatus::timed_out) {
                    return ReadStatus::timed_out;
                }
                if (wait_status != WaitStatus::signaled) {
                    return ReadStatus::failed;
                }
            }

            DWORD transferred = 0;
            const BOOL read_completed = GetOverlappedResult(pipe_.get(), &overlapped_, &transferred, FALSE);
            const DWORD error = read_completed ? ERROR_SUCCESS : GetLastError();
            if (!read_completed && (error == ERROR_IO_PENDING || error == ERROR_IO_INCOMPLETE)) {
                return ReadStatus::failed;
            }
            pending_ = false;

            if (transferred != 0) {
                received.append(buffer_.data(), transferred);
            }
            if (!read_completed) {
                if (is_eof(error)) {
                    output = std::move(received);
                    return ReadStatus::eof;
                }
                if (error == ERROR_MORE_DATA) {
                    continue;
                }
                LogError << "failed to complete hdc stdout read" << VAR(error);
                return ReadStatus::failed;
            }
        }
    }

private:
    static bool is_eof(DWORD error) { return error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF; }

    void cancel_pending_read()
    {
        if (!pending_) {
            return;
        }

        const BOOL cancelled = CancelIoEx(pipe_.get(), &overlapped_);
        const DWORD cancel_error = cancelled ? ERROR_SUCCESS : GetLastError();
        DWORD transferred = 0;
        const BOOL completed = GetOverlappedResult(pipe_.get(), &overlapped_, &transferred, TRUE);
        const DWORD completion_error = completed ? ERROR_SUCCESS : GetLastError();
        pending_ = false;

        if (!cancelled && cancel_error != ERROR_NOT_FOUND) {
            LogWarn << "failed to cancel hdc stdout read" << VAR(cancel_error);
        }
        if (!completed && completion_error != ERROR_OPERATION_ABORTED && !is_eof(completion_error)) {
            LogWarn << "failed to reap hdc stdout read" << VAR(completion_error);
        }
    }

private:
    UniqueHandle pipe_;
    UniqueHandle event_;
    OVERLAPPED overlapped_ { };
    // read_all() can return while I/O is pending; the buffer must live until
    // this reader's destructor has cancelled and reaped that operation.
    std::array<char, 64 * 1024> buffer_ { };
    bool pending_ = false;
};

void append_windows_argument(std::wstring& command_line, std::wstring_view argument)
{
    command_line.push_back(L'"');
    size_t backslashes = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        if (ch == L'"') {
            command_line.append(backslashes * 2 + 1, L'\\');
        }
        else {
            command_line.append(backslashes, L'\\');
        }
        backslashes = 0;
        command_line.push_back(ch);
    }
    // Backslashes before the closing quote must be doubled so that they remain
    // literal characters in the argument parsed by the Windows C runtime.
    command_line.append(backslashes * 2, L'\\');
    command_line.push_back(L'"');
}

bool build_windows_command_line(const std::filesystem::path& exec, const std::vector<std::string>& argv, std::wstring& command_line)
{
    if (exec.native().find(L'\0') != std::wstring::npos) {
        return false;
    }
    append_windows_argument(command_line, exec.native());
    for (const auto& arg : argv) {
        const std::wstring wide_arg = MAA_NS::to_u16(arg);
        if (wide_arg.find(L'\0') != std::wstring::npos) {
            return false;
        }
        command_line.push_back(L' ');
        append_windows_argument(command_line, wide_arg);
    }
    return true;
}

std::wstring make_windows_pipe_name()
{
    static std::atomic_uint64_t sequence = 0;
    const uint64_t id = sequence.fetch_add(1, std::memory_order_relaxed);
    return L"\\\\.\\pipe\\MaaHarmonyOS-HdcProcess-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(id);
}

bool run_windows_stream(
    const std::filesystem::path& exec,
    const std::vector<std::string>& argv,
    std::chrono::milliseconds timeout,
    std::string& output)
{
    std::wstring command_line;
    if (!build_windows_command_line(exec, argv, command_line)) {
        LogError << "hdc command line contains an embedded null character";
        return false;
    }

    constexpr DWORD kPipeBufferSize = 64 * 1024;
    SECURITY_ATTRIBUTES noninherited { sizeof(SECURITY_ATTRIBUTES), nullptr, FALSE };
    const std::wstring pipe_name = make_windows_pipe_name();
    UniqueHandle read_pipe(CreateNamedPipeW(
        pipe_name.c_str(),
        PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
        1,
        kPipeBufferSize,
        kPipeBufferSize,
        0,
        &noninherited));
    if (!read_pipe.valid()) {
        const DWORD error = GetLastError();
        LogError << "failed to create hdc stdout pipe" << VAR(error);
        return false;
    }

    SECURITY_ATTRIBUTES inherited { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
    UniqueHandle write_pipe(CreateFileW(pipe_name.c_str(), GENERIC_WRITE, 0, &inherited, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!write_pipe.valid()) {
        const DWORD error = GetLastError();
        LogError << "failed to open hdc stdout pipe writer" << VAR(error);
        return false;
    }
    UniqueHandle null_device(CreateFileW(
        L"NUL",
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &inherited,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!null_device.valid()) {
        const DWORD error = GetLastError();
        LogError << "failed to open null device for hdc" << VAR(error);
        return false;
    }

    std::array<HANDLE, 2> inherited_handles { write_pipe.get(), null_device.get() };
    ProcThreadAttributeList attributes;
    if (!attributes.initialize(inherited_handles.data(), static_cast<DWORD>(inherited_handles.size()))) {
        return false;
    }

    STARTUPINFOEXW startup { };
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = null_device.get();
    startup.StartupInfo.hStdOutput = write_pipe.get();
    startup.StartupInfo.hStdError = null_device.get();
    startup.lpAttributeList = attributes.get();

    UniqueHandle read_event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!read_event.valid()) {
        const DWORD error = GetLastError();
        LogError << "failed to create hdc stdout event" << VAR(error);
        return false;
    }
    WindowsPipeReader reader(std::move(read_pipe), std::move(read_event));

    const std::filesystem::path working_directory = exec.parent_path();
    PROCESS_INFORMATION process_info { };
    const WindowsDeadline deadline(timeout);
    if (!CreateProcessW(
            exec.c_str(),
            command_line.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
            nullptr,
            working_directory.empty() ? nullptr : working_directory.c_str(),
            &startup.StartupInfo,
            &process_info)) {
        const DWORD error = GetLastError();
        LogError << "failed to start hdc" << VAR(error) << VAR(exec) << VAR(argv);
        return false;
    }
    ChildProcess child(process_info.hProcess, process_info.hThread);

    // Only the child may retain the write end; otherwise this process would
    // prevent EOF even after every spawned process has exited.
    write_pipe.reset();
    null_device.reset();

    std::string received;
    const ReadStatus read_status = reader.read_all(deadline, received);
    if (read_status == ReadStatus::timed_out) {
        LogError << "hdc read timed out" << VAR(timeout) << VAR(exec) << VAR(argv);
        return false;
    }
    if (read_status != ReadStatus::eof) {
        return false;
    }

    // Match ChildPipeIOStream::release(): EOF does not imply process exit.
    constexpr std::chrono::milliseconds kProcessExitGrace { 100 };
    const WindowsDeadline process_deadline(kProcessExitGrace);
    const WaitStatus process_status = process_deadline.wait_for_handle(child.get());
    if (process_status == WaitStatus::timed_out) {
        LogError << "hdc process did not exit after stdout EOF" << VAR(kProcessExitGrace) << VAR(exec) << VAR(argv);
        return false;
    }
    if (process_status != WaitStatus::signaled) {
        return false;
    }

    DWORD exit_code = 0;
    if (!GetExitCodeProcess(child.get(), &exit_code)) {
        const DWORD error = GetLastError();
        LogError << "failed to query hdc exit code" << VAR(error);
        return false;
    }
    if (exit_code != 0) {
        LogWarn << "hdc exited unsuccessfully" << VAR(exit_code) << VAR(exec) << VAR(argv);
        return false;
    }

    output = std::move(received);
    return true;
}

} // namespace
#endif

HdcProcess::HdcProcess(std::filesystem::path hdc_path)
    : hdc_path_(std::move(hdc_path))
{
}

std::filesystem::path HdcProcess::executable() const
{
#if MAAUTILS_HAS_BOOST_PROCESS
    return boost::process::search_path(hdc_path_);
#else
    return hdc_path_;
#endif
}

bool HdcProcess::run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout, std::string& output) const
{
    std::filesystem::path exec;
    try {
        exec = executable();
    }
    catch (const std::exception& e) {
        LogError << "failed to resolve hdc executable" << VAR(hdc_path_) << e.what();
        return false;
    }
    catch (...) {
        LogError << "failed to resolve hdc executable with unknown error" << VAR(hdc_path_);
        return false;
    }
    std::error_code error;
    if (exec.empty() || !std::filesystem::exists(exec, error) || error) {
        LogError << "hdc executable not found" << VAR(hdc_path_) << VAR(exec);
        return false;
    }

    const auto start = std::chrono::steady_clock::now();
    std::string received;
    try {
#ifdef _WIN32
        const bool succeeded = run_windows_stream(exec, argv, timeout, received);
#else
        MAA_NS::ChildPipeIOStream stream(exec, argv);
        received = stream.read(timeout);
        const bool output_complete = stream.eof();
        const bool exited_successfully = stream.release();
        const bool succeeded = output_complete && exited_successfully;
#endif
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start);

        LogDebug << "hdc process finished" << VAR(exec) << VAR(argv) << VAR(timeout) << VAR(elapsed) << VAR(received.size())
                 << VAR(succeeded);
        // Binary payloads (inline snapshots, corrupted transfers) must never be
        // dumped verbatim into maafw.log.
        if (!received.empty() && received.size() < 4096) {
            LogDebug << "hdc output" << hdc_output::summarize_for_log(received);
        }
        if (!succeeded) {
            return false;
        }
        output = std::move(received);
        return true;
    }
    catch (const std::exception& e) {
        LogError << "failed to execute hdc" << VAR(exec) << VAR(argv) << e.what();
    }
    catch (...) {
        LogError << "failed to execute hdc with unknown error" << VAR(exec) << VAR(argv);
    }
    return false;
}

MAA_CTRL_UNIT_NS_END
