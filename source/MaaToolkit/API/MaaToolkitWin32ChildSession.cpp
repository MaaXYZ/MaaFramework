#include "MaaToolkit/Win32ChildSession/MaaToolkitWin32ChildSession.h"

#include <MaaFramework/Utility/MaaBuffer.h>

#include "MaaUtils/Logger.h"

#ifdef _WIN32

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
        bool initialized = false;
        bool reported = false;
        try {
            cs::check_hr(OleInitialize(nullptr), "Initialize RDP apartment");
            initialized = true;
            cs::ChildDesktop desktop;
            auto executable = cs::provider_path();
            desktop.connect(executable, stop.get());
            cs::ProviderLaunch provider;
            auto descriptor = provider.start(executable, desktop, stop.get());
            ready.set_value(std::move(descriptor));
            reported = true;
            while (cs::pump(stop.get(), 500) && desktop.connected()) {
                // The control needs an active STA message pump for the lifetime of its connection.
            }
        }
        catch (const std::exception& ex) {
            LogError << ex.what();
        }
        if (!reported) {
            ready.set_value({});
        }
        if (initialized) {
            OleUninitialize();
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
#ifdef _WIN32
    try {
        auto session = std::make_unique<MaaToolkitWin32ChildSession>();
        cs::check_win32(session->stop != nullptr, "Create child-session stop event");
        std::promise<std::string> ready;
        auto result = ready.get_future();
        session->apartment = std::thread(&MaaToolkitWin32ChildSession::run, session.get(), std::move(ready));
        const auto descriptor = result.get();
        if (descriptor.empty() || !MaaStringBufferSetEx(connection, descriptor.data(), descriptor.size())) {
            return nullptr;
        }
        return session.release();
    }
    catch (const std::exception& ex) {
        LogError << ex.what();
        return nullptr;
    }
#else
    LogError << "Windows RDP child sessions require Windows";
    return nullptr;
#endif
}

void MaaToolkitWin32ChildSessionDestroy(MaaToolkitWin32ChildSession* session)
{
#ifdef _WIN32
    delete session;
#else
    (void)session;
#endif
}
