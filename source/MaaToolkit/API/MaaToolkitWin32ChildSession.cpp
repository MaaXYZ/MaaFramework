#include "MaaToolkit/Win32ChildSession/MaaToolkitWin32ChildSession.h"

#include <MaaFramework/Utility/MaaBuffer.h>

#include "MaaUtils/Logger.h"

#ifdef MAA_WITH_WIN32_CHILD_SESSION

#include <format>
#include <vector>

#include "MaaUtils/ScopeLeave.hpp"
#include "Win32ChildSession/HostProtocol.h"

namespace cs = maa::toolkit::child_session;

namespace
{
std::filesystem::path host_path()
{
    static const wchar_t anchor = 0;
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, &anchor, &module)) {
        return { };
    }
    std::wstring path(32768, L'\0');
    const auto size = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!size || size >= path.size()) {
        return { };
    }
    path.resize(size);
    return std::filesystem::path(path).parent_path() / L"MaaChildSessionHost.exe";
}

bool make_pipe(cs::Handle& reader, cs::Handle& writer, bool inherit_reader)
{
    HANDLE r = nullptr, w = nullptr;
    if (!CreatePipe(&r, &w, nullptr, 8192)) {
        return false;
    }
    reader.reset(r);
    writer.reset(w);
    return SetHandleInformation(inherit_reader ? r : w, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
}

cs::Handle launch(HANDLE job, HANDLE commands, HANDLE replies)
{
    const auto path = host_path();
    if (!path.is_absolute()) {
        return { };
    }
    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
    std::vector<BYTE> storage(bytes);
    STARTUPINFOEXW startup { };
    startup.StartupInfo.cb = sizeof(startup);
    auto& attrs = startup.lpAttributeList;
    attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(attrs, 2, 0, &bytes)) {
        return { };
    }
    OnScopeLeave([&] { DeleteProcThreadAttributeList(attrs); });
    // Assign atomically: even a caller crash during CreateProcess must not orphan the helper.
    HANDLE handles[] = { commands, replies };
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles, sizeof(handles), nullptr, nullptr)
        || !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job, sizeof(job), nullptr, nullptr)) {
        return { };
    }
    auto args = std::format(L"\"{}\" {} {}", path.native(), reinterpret_cast<uintptr_t>(commands), reinterpret_cast<uintptr_t>(replies));
    PROCESS_INFORMATION pi { };
    if (!cs::check_win32(
            CreateProcessW(
                path.c_str(),
                args.data(),
                nullptr,
                nullptr,
                TRUE,
                EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                nullptr,
                path.parent_path().c_str(),
                &startup.StartupInfo,
                &pi),
            "Launch child-session host")) {
        return { };
    }
    CloseHandle(pi.hThread);
    return cs::Handle(pi.hProcess);
}
} // namespace

struct MaaToolkitWin32ChildSession
{
    cs::Handle job { CreateJobObjectW(nullptr, nullptr) };
    cs::Handle process;
    cs::Handle keep_alive;

    bool start(cs::Handle& reply)
    {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits { };
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        cs::Handle input, output;
        if (!job || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))
            || !make_pipe(input, keep_alive, true) || !make_pipe(reply, output, false)) {
            return false;
        }
        process = launch(job.get(), input.get(), output.get());
        return process != nullptr;
    }

    bool receive(HANDLE pipe, void* data, DWORD length, ULONGLONG deadline)
    {
        while (GetTickCount64() < deadline) {
            DWORD available = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
                return false;
            }
            if (available >= length) {
                return cs::receive_bytes(pipe, data, length);
            }
            if (WaitForSingleObject(process.get(), 30) != WAIT_TIMEOUT) {
                return false;
            }
        }
        return false;
    }

    bool publish(MaaStringBuffer* connection)
    {
        cs::Handle reply;
        if (!start(reply)) {
            return false;
        }
        const auto deadline = GetTickCount64() + 600000;
        cs::Startup startup;
        if (!receive(reply.get(), &startup, sizeof(startup), deadline) || startup.protocol != cs::Startup::version) {
            return false;
        }
        char descriptor[cs::Startup::max_size];
        return startup.size && startup.size <= sizeof(descriptor) && receive(reply.get(), descriptor, startup.size, deadline)
               && MaaStringBufferSetEx(connection, descriptor, startup.size);
    }

    ~MaaToolkitWin32ChildSession()
    {
        keep_alive.reset();
        if (!process) {
            return;
        }
        if (WaitForSingleObject(process.get(), 30000) != WAIT_OBJECT_0) {
            LogError << "Child-session host shutdown timed out";
            TerminateProcess(process.get(), ERROR_TIMEOUT);
            if (WaitForSingleObject(process.get(), 5000) != WAIT_OBJECT_0) {
                LogError << "Could not confirm child-session host exit";
            }
        }
    }
};
#endif

MaaToolkitWin32ChildSession* MaaToolkitWin32ChildSessionStartProvider(MaaStringBuffer* connection)
{
    if (!connection || !MaaStringBufferClear(connection)) {
        return nullptr;
    }
#ifdef MAA_WITH_WIN32_CHILD_SESSION
    try {
        auto session = std::make_unique<MaaToolkitWin32ChildSession>();
        if (session->publish(connection)) {
            return session.release();
        }
    }
    catch (const std::exception& ex) {
        LogError << "Failed to start child-session host" << ex.what();
    }
    MaaStringBufferClear(connection);
#else
    LogError << "Windows RDP child sessions are unavailable in this build";
#endif
    return nullptr;
}

void MaaToolkitWin32ChildSessionDestroy(MaaToolkitWin32ChildSession* session)
{
#ifdef MAA_WITH_WIN32_CHILD_SESSION
    delete session;
#else
    (void)session;
#endif
}
