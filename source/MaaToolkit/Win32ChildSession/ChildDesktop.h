#pragma once

#ifdef _WIN32

#include "SessionSupport.h"

namespace maa::toolkit::child_session
{
class ChildDesktop
{
public:
    ~ChildDesktop();
    bool connect(const std::filesystem::path& provider, HANDLE stop);
    bool connected() const;
    bool verify_session() const;

    DWORD session_id() const { return session_id_; }

    const std::wstring& user_sid() const { return user_sid_; }

private:
    std::optional<LONGLONG> reusable_logon(DWORD parent, DWORD previous) const;
    bool create_client();
    bool configure_client(IUnknown* control);
    bool wait_for_logon(HANDLE stop, DWORD parent, DWORD previous, LONGLONG previous_logon);
    HRESULT verify_logon(DWORD parent, DWORD previous, LONGLONG previous_logon, const FILETIME& started);
    void disconnect();
    std::optional<short> connection_state() const;
    Handle reservation_;
    HMODULE atl_ = nullptr;
    HWND window_ = nullptr;
    ComPtr<IDispatch> client_;
    DWORD session_id_ = 0;
    LONGLONG logon_time_ = 0;
    std::wstring user_sid_;
};
} // namespace maa::toolkit::child_session

#endif
