#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "MaaAgent/IpcSocketFile.hpp"
#include "MaaUtils/ScopeLeave.hpp"
#include "MaaUtils/Uuid.h"

#if __has_include(<afunix.h>)
#include <afunix.h>

int test_ipc_socket_file()
{
    WSADATA data {};
    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        return 1;
    }
    OnScopeLeave([] { WSACleanup(); });

    SOCKET listener = socket(AF_UNIX, SOCK_STREAM, 0);
    if (listener == INVALID_SOCKET) {
        return WSAGetLastError() == WSAEAFNOSUPPORT ? 0 : 2;
    }
    OnScopeLeave([&] { closesocket(listener); });

    const auto name = "maa-" + MAA_NS::make_uuid() + ".sock";
    const std::filesystem::path path(name);
    const std::filesystem::path moved(name + ".moved");
    SOCKADDR_UN address {};
    address.sun_family = AF_UNIX;
    const auto* endpoint = reinterpret_cast<const sockaddr*>(&address);
    if (strcpy_s(address.sun_path, name.c_str()) || bind(listener, endpoint, sizeof(address))) {
        return 3;
    }
    OnScopeLeave([&] {
        DeleteFileW(path.c_str());
        DeleteFileW(moved.c_str());
    });

    // Deny DELETE access while the cleanup handle is first requested.
    constexpr DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE;
    HANDLE blocker = CreateFileW(path.c_str(), FILE_READ_DATA, share, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (blocker == INVALID_HANDLE_VALUE) {
        return 4;
    }
    MAA_AGENT_NS::IpcSocketFile file;
    file.open(path);
    CloseHandle(blocker);

    SOCKET peer = socket(AF_UNIX, SOCK_STREAM, 0);
    if (peer == INVALID_SOCKET) {
        return 5;
    }
    OnScopeLeave([&] { closesocket(peer); });
    if (listen(listener, 1) || connect(peer, endpoint, sizeof(address)) || !MoveFileW(path.c_str(), moved.c_str())) {
        return 6;
    }
    std::ofstream(path) << "keep";
    file.reset();
    std::string contents;
    std::ifstream(path) >> contents;
    const bool removed = GetFileAttributesW(moved.c_str()) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
    return removed && contents == "keep" ? 0 : 7;
}
#else
int test_ipc_socket_file()
{
    return 0;
}
#endif
