#include "MaaToolkit/Win32ChildSession/MaaToolkitWin32ChildSession.h"

#include <MaaFramework/Utility/MaaBuffer.h>

#include "MaaUtils/Logger.h"

#ifdef MAA_WITH_WIN32_CHILD_SESSION

#include <future>
#include <thread>

#include "Win32ChildSession/ProviderLaunch.h"

namespace cs = maa::toolkit::child_session;

struct MaaToolkitWin32ChildSession
{
    cs::Handle stop { CreateEventW(nullptr, TRUE, FALSE, nullptr) };
    std::thread apartment;

    ~MaaToolkitWin32ChildSession()
    {
        if (!apartment.joinable()) {
            return;
        }
        SetEvent(stop.get());
        apartment.join();
    }

    void run(std::promise<std::string> ready)
    {
        if (!cs::check_hr(OleInitialize(nullptr), "Initialize RDP apartment")) {
            ready.set_value({ });
            return;
        }
        OnScopeLeave([] { OleUninitialize(); });

        cs::ChildDesktop desktop;
        cs::ProviderLaunch provider;
        std::string descriptor;
        try {
            const auto executable = cs::provider_path();
            if (!executable.empty() && desktop.connect(executable, stop.get())) {
                descriptor = provider.start(executable, desktop, stop.get());
            }
        }
        catch (const std::exception& ex) {
            LogError << "Failed to start child-session Provider" << ex.what();
        }
        const bool started = !descriptor.empty();
        ready.set_value(std::move(descriptor));
        if (!started) {
            return;
        }
        // The control needs an active STA message pump for the lifetime of its connection.
        while (cs::pump(stop.get(), 500) && desktop.connected()) {
        }
    }
};

#endif

MaaToolkitWin32ChildSession* MaaToolkitWin32ChildSessionStartProvider(MaaStringBuffer* connection)
{
    LogFunc;
    if (!connection || !MaaStringBufferClear(connection)) {
        return nullptr;
    }
#ifdef MAA_WITH_WIN32_CHILD_SESSION
    auto session = std::unique_ptr<MaaToolkitWin32ChildSession>(new (std::nothrow) MaaToolkitWin32ChildSession);
    if (!session || !cs::check_win32(session->stop != nullptr, "Create child-session stop event")) {
        return nullptr;
    }
    try {
        std::promise<std::string> ready;
        auto result = ready.get_future();
        session->apartment = std::thread(&MaaToolkitWin32ChildSession::run, session.get(), std::move(ready));
        const auto descriptor = result.get();
        if (!descriptor.empty() && MaaStringBufferSetEx(connection, descriptor.data(), descriptor.size())) {
            return session.release();
        }
    }
    catch (const std::exception& ex) {
        LogError << "Failed to publish child-session connection" << ex.what();
    }
    return nullptr;
#else
    LogError << "Windows RDP child sessions are unavailable in this build";
    return nullptr;
#endif
}

void MaaToolkitWin32ChildSessionDestroy(MaaToolkitWin32ChildSession* session)
{
#ifdef MAA_WITH_WIN32_CHILD_SESSION
    delete session;
#else
    (void)session;
#endif
}

MaaBool MaaToolkitWin32ChildSessionLogoff(void)
{
#ifdef MAA_WITH_WIN32_CHILD_SESSION
    const auto child = cs::child_id();
    if (!child) {
        return false;
    }
    if (*child == cs::no_session) {
        return true;
    }
    DWORD parent = 0;
    if (!*child || !ProcessIdToSessionId(GetCurrentProcessId(), &parent) || *child == parent) {
        return false;
    }

    // WTS can retain a stale child ID or deny queries briefly during logoff.
    WTSINFOW info { };
    if (cs::session_info(*child, info, true) == S_FALSE) {
        return true;
    }
    const auto logon = info.LogonTime.QuadPart;
    if (!WTSLogoffSession(WTS_CURRENT_SERVER_HANDLE, *child, FALSE)) {
        const auto error = GetLastError();
        if (error != ERROR_CTX_WINSTATION_NOT_FOUND && error != ERROR_FILE_NOT_FOUND) {
            LogError << "WTSLogoffSession" << VAR(error);
            return false;
        }
        return true;
    }
    const auto deadline = GetTickCount64() + 15000;
    while (GetTickCount64() < deadline) {
        Sleep(100);
        const auto status = cs::session_info(*child, info, true);
        if (status == S_FALSE || (status == S_OK && logon && info.LogonTime.QuadPart && info.LogonTime.QuadPart != logon)) {
            return true;
        }
        if (FAILED(status) && status != E_PENDING) {
            return false;
        }
    }
    LogWarn << "Could not confirm child desktop logoff" << VAR(*child);
    return false;
#else
    return false;
#endif
}
