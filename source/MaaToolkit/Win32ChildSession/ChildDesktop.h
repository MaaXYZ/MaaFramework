#pragma once

#ifdef _WIN32

#include "SessionSupport.h"

namespace maa::toolkit::child_session
{
class ChildDesktop
{
public:
    ~ChildDesktop();
    void connect(const std::filesystem::path& provider, HANDLE stop);
    bool connected() const;
    void verify_session() const;

    DWORD session_id() const { return session_id_; }

    const std::wstring& user_sid() const { return user_sid_; }

private:
    void disconnect();
    short connection_state() const;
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
