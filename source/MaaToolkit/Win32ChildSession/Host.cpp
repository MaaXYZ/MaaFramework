#include "HostProtocol.h"
#include "MaaUtils/ScopeLeave.hpp"
#include "ProviderLaunch.h"

namespace cs = maa::toolkit::child_session;

namespace
{
bool run(HANDLE input, HANDLE output)
{
    cs::ChildDesktop desktop;
    cs::ProviderLaunch provider;
    const auto path = cs::provider_path();
    if (path.empty() || !desktop.connect(path, nullptr)) {
        return false;
    }
    const auto descriptor = provider.start(path, desktop, nullptr);
    if (descriptor.empty() || descriptor.size() > cs::Startup::max_size) {
        return false;
    }
    cs::Startup reply;
    reply.size = static_cast<DWORD>(descriptor.size());
    if (!cs::send_bytes(output, &reply, sizeof(reply)) || !cs::send_bytes(output, descriptor.data(), reply.size)) {
        return false;
    }

    // Destroy closes the writer. Keep pumping the ActiveX apartment until then.
    while (PeekNamedPipe(input, nullptr, 0, nullptr, nullptr, nullptr) && cs::pump(nullptr, 100) && desktop.connected()) {
    }
    return true;
}

cs::Handle endpoint(const wchar_t* value)
{
    wchar_t* end = nullptr;
    cs::Handle handle(reinterpret_cast<HANDLE>(wcstoull(value, &end, 10)));
    if (*end || GetFileType(handle.get()) != FILE_TYPE_PIPE || !SetHandleInformation(handle.get(), HANDLE_FLAG_INHERIT, 0)) {
        return { };
    }
    return handle;
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3) {
        return EXIT_FAILURE;
    }
    auto input = endpoint(argv[1]);
    auto output = endpoint(argv[2]);
    if (!input || !output || !cs::check_hr(OleInitialize(nullptr), "Initialize RDP apartment")) {
        return EXIT_FAILURE;
    }
    OnScopeLeave([] { OleUninitialize(); });
    try {
        return run(input.get(), output.get()) ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    catch (const std::exception& ex) {
        LogError << "Child-session host failed" << ex.what();
        return EXIT_FAILURE;
    }
}
