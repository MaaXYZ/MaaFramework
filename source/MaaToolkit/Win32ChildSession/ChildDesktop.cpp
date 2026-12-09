#ifdef _WIN32

#include "ChildDesktop.h"

#include <ocidl.h>
#include <sddl.h>
#include <shellapi.h>
#include <wrl/implements.h>
#include <wtsapi32.h>

#include <format>
#include <optional>
#include <vector>

#include "MaaUtils/Logger.h"
#include "MaaUtils/ScopeLeave.hpp"

namespace maa::toolkit::child_session
{
namespace
{
namespace wrl = Microsoft::WRL;

// IMsRdpExtendedSettings is a vtable-only interface from the mstscax type library.
constexpr IID extended_settings_iid { 0x302d8188, 0x0052, 0x4807, { 0x80, 0x6a, 0x36, 0x2b, 0x62, 0x8f, 0x9a, 0xc5 } };

struct ExtendedSettings : IUnknown
{
    virtual HRESULT STDMETHODCALLTYPE put_Property(BSTR name, VARIANT* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Property(BSTR name, VARIANT* value) = 0;
};

MIDL_INTERFACE("336d5562-efa8-482e-8cb3-c5c0fc7a7db6") RdpEvents : IDispatch {};

class LogonEvents final : public wrl::RuntimeClass<wrl::RuntimeClassFlags<wrl::ClassicCom>, wrl::ChainInterfaces<RdpEvents, IDispatch>>
{
public:
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* count) override
    {
        *count = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT, LCID, ITypeInfo**) override { return DISP_E_BADINDEX; }

    HRESULT STDMETHODCALLTYPE GetIDsOfNames(REFIID, LPOLESTR*, UINT, LCID, DISPID*) override { return DISP_E_UNKNOWNNAME; }

    HRESULT STDMETHODCALLTYPE Invoke(DISPID id, REFIID, LCID, WORD, DISPPARAMS*, VARIANT*, EXCEPINFO*, UINT*) override
    {
        constexpr DISPID login_complete = 3; // IMsTscAxEvents::OnLoginComplete
        if (id != login_complete) {
            return S_OK;
        }
        logged_on = true;
        LogInfo << "RDP logon completed";
        return S_OK;
    }

    bool logged_on = false;
};

constexpr wchar_t registry_key[] = L"Software\\MaaFramework\\Win32ChildSession";
constexpr DWORD no_session = 0xffffffff;
constexpr long desktop_width = 1920;
constexpr long desktop_height = 1080;

void invoke(IDispatch* client, const wchar_t* name, WORD flags, Variant* value = nullptr, Variant* result = nullptr)
{
    DISPID member = 0;
    LPOLESTR member_name = const_cast<wchar_t*>(name);
    check_hr(client->GetIDsOfNames(IID_NULL, &member_name, 1, LOCALE_USER_DEFAULT, &member), "RDP member lookup");

    DISPID property = DISPID_PROPERTYPUT;
    DISPPARAMS params {};
    if (value) {
        params = { value, &property, 1, 1 };
    }
    check_hr(client->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, flags, &params, result, nullptr, nullptr), "RDP invocation");
}

void set_property(IDispatch* client, const wchar_t* name, Variant value)
{
    invoke(client, name, DISPATCH_PROPERTYPUT, &value);
}

// Resolve the Windows 8+ functions lazily so unsupported systems can still load MaaToolkit.
template <typename T>
T child_session_api(const char* name)
{
    auto proc = GetProcAddress(GetModuleHandleW(L"wtsapi32.dll"), name);
    check_win32(proc != nullptr, name);
    return reinterpret_cast<T>(proc);
}

DWORD child_id()
{
    DWORD child = no_session;
    static const auto get_child = child_session_api<BOOL(WINAPI*)(PULONG)>("WTSGetChildSessionId");
    if (!get_child(&child) && GetLastError() != ERROR_NOT_FOUND) {
        check_win32(FALSE, "WTSGetChildSessionId");
    }
    return child;
}

std::optional<WTSINFOW> session_info(DWORD id, bool wait_for_logon = false)
{
    LPWSTR buffer = nullptr;
    DWORD length = 0;
    if (!WTSQuerySessionInformationW(nullptr, id, WTSSessionInfo, &buffer, &length)) {
        const auto error = GetLastError();
        // The child ID can be published before the signed-in user can query its session.
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_CTX_WINSTATION_NOT_FOUND || (wait_for_logon && error == ERROR_ACCESS_DENIED)) {
            return std::nullopt;
        }
        throw std::system_error(error, std::system_category(), "WTSSessionInfo");
    }
    std::unique_ptr<WCHAR, decltype(&WTSFreeMemory)> info(buffer, &WTSFreeMemory);
    if (length < sizeof(WTSINFOW)) {
        throw std::runtime_error("Incomplete Windows session information");
    }
    return *reinterpret_cast<WTSINFOW*>(buffer);
}

std::wstring sid_text(PSID sid)
{
    LPWSTR text = nullptr;
    check_win32(ConvertSidToStringSidW(sid, &text), "ConvertSidToStringSid");
    LocalMemory owned_text(text);
    return text;
}

std::wstring current_account()
{
    HANDLE raw = nullptr;
    check_win32(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw), "Query current account");
    Handle token(raw);
    DWORD length = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &length);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) {
        check_win32(FALSE, "Query current SID");
    }
    std::vector<BYTE> buffer(length);
    check_win32(GetTokenInformation(token.get(), TokenUser, buffer.data(), length, &length), "Query current SID");
    return sid_text(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid);
}

std::wstring user_sid_for_session(DWORD id)
{
    auto query_name = [id](WTS_INFO_CLASS field) {
        LPWSTR buffer = nullptr;
        DWORD length = 0;
        check_win32(WTSQuerySessionInformationW(nullptr, id, field, &buffer, &length), "WTS session account");
        std::unique_ptr<WCHAR, decltype(&WTSFreeMemory)> data(buffer, &WTSFreeMemory);
        return data ? std::wstring(data.get()) : std::wstring {};
    };
    const auto user = query_name(WTSUserName);
    if (user.empty()) {
        return {};
    }
    const auto account = query_name(WTSDomainName) + L"\\" + user;
    DWORD sid_length = 0;
    DWORD domain_length = 0;
    SID_NAME_USE type {};
    LookupAccountNameW(nullptr, account.c_str(), nullptr, &sid_length, nullptr, &domain_length, &type);
    const auto error = GetLastError();
    if (error == ERROR_NONE_MAPPED) {
        return {};
    }
    if (error != ERROR_INSUFFICIENT_BUFFER) {
        throw std::system_error(error, std::system_category(), "LookupAccountName");
    }
    std::vector<BYTE> sid(sid_length);
    std::wstring domain(domain_length, L'\0');
    check_win32(
        LookupAccountNameW(nullptr, account.c_str(), sid.data(), &sid_length, domain.data(), &domain_length, &type),
        "LookupAccountName");
    return sid_text(sid.data());
}

void enable_sessions_with_elevation(const std::filesystem::path& provider, DWORD error)
{
    if (error != ERROR_ACCESS_DENIED && error != ERROR_PRIVILEGE_NOT_HELD && error != ERROR_ELEVATION_REQUIRED) {
        throw std::system_error(error, std::system_category(), "WTSEnableChildSessions");
    }
    SHELLEXECUTEINFOW launch { sizeof(launch) };
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    launch.lpVerb = L"runas";
    const auto directory = provider.parent_path();
    launch.lpDirectory = directory.c_str();
    launch.lpFile = provider.c_str();
    launch.lpParameters = L"--enable-child-sessions";
    launch.nShow = SW_HIDE;
    check_win32(ShellExecuteExW(&launch), "Authorize Windows child sessions");
    Handle helper(launch.hProcess);
    DWORD status = 1;
    if (WaitForSingleObject(helper.get(), 30000) != WAIT_OBJECT_0 || !GetExitCodeProcess(helper.get(), &status) || status != 0) {
        throw std::runtime_error("Windows could not enable child sessions");
    }
}

void enable_sessions(const std::filesystem::path& provider)
{
    LogFunc;
    BOOL enabled = FALSE;
    static const auto is_enabled = child_session_api<BOOL(WINAPI*)(PBOOL)>("WTSIsChildSessionsEnabled");
    static const auto enable = child_session_api<BOOL(WINAPI*)(BOOL)>("WTSEnableChildSessions");
    check_win32(is_enabled(&enabled), "WTSIsChildSessionsEnabled");
    if (enabled) {
        return;
    }
    if (!enable(TRUE)) {
        enable_sessions_with_elevation(provider, GetLastError());
    }
    check_win32(is_enabled(&enabled), "WTSIsChildSessionsEnabled");
    if (!enabled) {
        throw std::runtime_error("Windows child sessions are still disabled after enabling them");
    }
}

LONGLONG saved_logon(const std::wstring& name)
{
    LONGLONG value = 0;
    DWORD size = sizeof(value);
    const auto status = RegGetValueW(HKEY_CURRENT_USER, registry_key, name.c_str(), RRF_RT_REG_QWORD, nullptr, &value, &size);
    return status == ERROR_SUCCESS ? value : 0;
}

std::wstring marker_name(DWORD parent, DWORD child)
{
    return std::to_wstring(parent) + L"-" + std::to_wstring(child);
}

LONGLONG reusable_logon(DWORD parent, DWORD previous, const std::wstring& user_sid)
{
    if (previous == no_session) {
        return 0;
    }
    // WTS can retain a child ID after an interrupted sign-in even though the session is gone.
    const auto info = session_info(previous);
    if (!info) {
        return 0;
    }
    const auto logon = info->LogonTime.QuadPart;
    if (info->State != WTSDisconnected || !logon || saved_logon(marker_name(parent, previous)) != logon
        || user_sid_for_session(previous) != user_sid) {
        throw std::runtime_error("An existing child desktop is active or belongs to another client");
    }
    return logon;
}

void configure_client(IUnknown* control, ComPtr<IDispatch>& client)
{
    ComPtr<ExtendedSettings> extended;
    check_hr(control->QueryInterface(extended_settings_iid, reinterpret_cast<void**>(extended.GetAddressOf())), "IMsRdpExtendedSettings");
    Variant enabled(true);
    Variant property(L"ConnectToChildSession");
    check_hr(extended->put_Property(property.bstrVal, &enabled), "Set ConnectToChildSession");
    Variant mode;
    check_hr(extended->get_Property(property.bstrVal, &mode), "Read ConnectToChildSession");
    if (mode.vt != VT_BOOL || mode.boolVal == VARIANT_FALSE) {
        throw std::runtime_error("RDP control did not enable child-session mode");
    }
    // Seize moves the child cursor. The hidden RDP client must not mirror that move onto the parent desktop.
    check_hr(extended->put_Property(Variant(L"IgnoreServerGeneratedMouseMoves").bstrVal, &enabled), "Set IgnoreServerGeneratedMouseMoves");
    check_hr(control->QueryInterface(IID_PPV_ARGS(&client)), "RDP ActiveX IDispatch");
    set_property(client.Get(), L"Server", Variant(L"localhost"));
    set_property(client.Get(), L"DesktopWidth", Variant(desktop_width));
    set_property(client.Get(), L"DesktopHeight", Variant(desktop_height));
    set_property(client.Get(), L"ColorDepth", Variant(32L));

    Variant advanced;
    invoke(client.Get(), L"AdvancedSettings8", DISPATCH_PROPERTYGET, nullptr, &advanced);
    if (advanced.vt != VT_DISPATCH || !advanced.pdispVal) {
        throw std::runtime_error("RDP advanced settings unavailable");
    }
    set_property(advanced.pdispVal, L"EnableCredSspSupport", Variant(true));
    set_property(advanced.pdispVal, L"EnableAutoReconnect", Variant(false));
    set_property(advanced.pdispVal, L"RedirectClipboard", Variant(false));
    set_property(advanced.pdispVal, L"RedirectDrives", Variant(false));
}

} // namespace

bool pump(HANDLE stop, DWORD timeout)
{
    if (MsgWaitForMultipleObjectsEx(stop ? 1 : 0, stop ? &stop : nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE) == WAIT_FAILED) {
        check_win32(FALSE, "RDP message pump");
    }
    MSG msg {};
    const bool has_message = PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE);
    if (has_message && msg.message == WM_QUIT) {
        return false;
    }
    if (has_message) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return !stop || WaitForSingleObject(stop, 0) == WAIT_TIMEOUT;
}

short ChildDesktop::connection_state() const
{
    Variant state;
    invoke(client_.Get(), L"Connected", DISPATCH_PROPERTYGET, nullptr, &state);
    if (state.vt != VT_I2) {
        throw std::runtime_error("RDP control returned an invalid connection state");
    }
    return state.iVal;
}

bool ChildDesktop::connected() const
{
    return connection_state() == 1;
}

void ChildDesktop::verify_session() const
{
    if (!connected() || child_id() != session_id_) {
        throw std::runtime_error("The RDP child desktop has disconnected");
    }
    const auto info = session_info(session_id_);
    if (!info || info->State != WTSActive || info->LogonTime.QuadPart != logon_time_) {
        throw std::runtime_error("The RDP child desktop changed during Provider launch");
    }
}

void ChildDesktop::connect(const std::filesystem::path& provider, HANDLE stop)
{
    // Named-object lifetime, rather than mutex ownership, also covers two calls from the same thread.
    reservation_.reset(CreateMutexW(nullptr, FALSE, L"Global\\MaaFramework.Win32ChildSession"));
    const auto reservation_error = GetLastError();
    check_win32(reservation_ != nullptr, "Reserve child session");
    if (reservation_error == ERROR_ALREADY_EXISTS) {
        throw std::runtime_error("Another Toolkit client owns the child session");
    }

    DWORD parent = no_session;
    check_win32(ProcessIdToSessionId(GetCurrentProcessId(), &parent), "Parent session ID");
    LogInfo << "Opening RDP child desktop" << VAR(parent);
    if (parent == 0) {
        throw std::runtime_error("RDP child desktops require an interactive Windows session");
    }
    user_sid_ = current_account();
    if (user_sid_for_session(parent) != user_sid_) {
        throw std::runtime_error("The caller must be signed in as the desktop owner");
    }
    enable_sessions(provider);
    const DWORD previous = child_id();
    if (previous == parent) {
        throw std::runtime_error("The child desktop must be separate from the parent");
    }
    const auto previous_logon = reusable_logon(parent, previous, user_sid_);

    LogInfo << "Creating RDP ActiveX control";
    atl_ = LoadLibraryExW(L"atl.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    check_win32(atl_ != nullptr, "Load Windows ActiveX host");
    using Init = BOOL(WINAPI*)();
    using GetControl = HRESULT(WINAPI*)(HWND, IUnknown**);
    auto init = reinterpret_cast<Init>(GetProcAddress(atl_, "AtlAxWinInit"));
    auto get_control = reinterpret_cast<GetControl>(GetProcAddress(atl_, "AtlAxGetControl"));
    if (!init || !get_control || !init()) {
        throw std::runtime_error("Windows ActiveX hosting unavailable");
    }
    // Keep the apartment and its hidden host alive until the API handle is destroyed.
    window_ = CreateWindowExW(
        WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        L"AtlAxWin",
        L"{A0C63C30-F08D-4AB4-907C-34905D770C7D}",
        WS_POPUP,
        0,
        0,
        desktop_width,
        desktop_height,
        nullptr,
        nullptr,
        GetModuleHandleW(nullptr),
        nullptr);
    check_win32(window_ != nullptr, "Create RDP ActiveX window");
    ComPtr<IUnknown> control;
    check_hr(get_control(window_, &control), "Get RDP ActiveX control");
    configure_client(control.Get(), client_);
    ComPtr<IConnectionPointContainer> container;
    ComPtr<IConnectionPoint> events;
    check_hr(control.As(&container), "Get RDP event source");
    check_hr(container->FindConnectionPoint(__uuidof(RdpEvents), &events), "Find RDP logon events");
    auto logon_events = wrl::Make<LogonEvents>();
    if (!logon_events) {
        throw std::bad_alloc();
    }
    DWORD cookie = 0;
    check_hr(events->Advise(logon_events.Get(), &cookie), "Subscribe to RDP logon");
    OnScopeLeave([&] { events->Unadvise(cookie); });
    LogInfo << "Connecting to RDP child desktop";
    FILETIME started;
    GetSystemTimeAsFileTime(&started);
    invoke(client_.Get(), L"Connect", DISPATCH_METHOD);

    auto last_state = connection_state();
    LogInfo << "RDP connection request submitted" << VAR(last_state);
    auto ready_deadline = GetTickCount64() + 60000;
    while (pump(stop, 100)) {
        const auto state = connection_state();
        if (state == 0 && last_state != 0) {
            Variant reason;
            invoke(client_.Get(), L"ExtendedDisconnectReason", DISPATCH_PROPERTYGET, nullptr, &reason);
            check_hr(VariantChangeType(&reason, &reason, 0, VT_I4), "RDP extended disconnect reason");
            throw std::runtime_error(std::format("RDP disconnected during sign-in (extended reason {})", reason.lVal));
        }
        if (state != last_state) {
            LogInfo << "RDP connection state changed" << VAR(state);
            last_state = state;
            ready_deadline = GetTickCount64() + 60000;
        }
        // ActiveX manages the transport timeout and can run a modal Windows sign-in dialog here.
        // Give WTS its own readiness deadline once the connection has finished.
        if (state != 2 && GetTickCount64() >= ready_deadline) {
            break;
        }
        // WTS can report Active before Windows finishes signing in and can run an interactive task.
        if (state != 1 || (!previous_logon && !logon_events->logged_on)) {
            continue;
        }
        const auto child = child_id();
        if (child == no_session || !child || child == parent) {
            continue;
        }
        const auto info = session_info(child, true);
        if (!info || info->State != WTSActive || !info->LogonTime.QuadPart) {
            continue;
        }
        const auto logon = info->LogonTime;
        const FILETIME logged_on { logon.LowPart, static_cast<DWORD>(logon.HighPart) };
        const bool expected_logon =
            previous_logon ? previous == child && previous_logon == logon.QuadPart : CompareFileTime(&logged_on, &started) >= 0;
        if (!expected_logon) {
            throw std::runtime_error("Child desktop identity changed");
        }
        const auto sid = user_sid_for_session(child);
        if (sid.empty()) {
            // WTS can report an active session before its logon account is available.
            continue;
        }
        if (sid != user_sid_) {
            throw std::runtime_error("Child desktop belongs to a different account");
        }
        const auto name = marker_name(parent, child);
        const auto status =
            RegSetKeyValueW(HKEY_CURRENT_USER, registry_key, name.c_str(), REG_QWORD, &info->LogonTime, sizeof(info->LogonTime));
        if (status != ERROR_SUCCESS) {
            throw std::system_error(status, std::system_category(), "Remember child desktop logon");
        }
        session_id_ = child;
        logon_time_ = info->LogonTime.QuadPart;
        LogInfo << "Connected to RDP child desktop" << VAR(child);
        return;
    }
    LogWarn << "Stopped waiting for an active RDP child desktop" << VAR(last_state) << VAR(logon_events->logged_on);
    throw std::runtime_error("RDP child desktop did not connect");
}

void ChildDesktop::disconnect()
{
    if (!client_) {
        return;
    }
    // Disconnect this specific client, never a numeric WTS ID which may have been reused.
    try {
        if (connection_state() != 0) {
            invoke(client_.Get(), L"Disconnect", DISPATCH_METHOD);
        }
        // Disconnect is asynchronous even when startup failed before recording a session ID.
        const auto deadline = GetTickCount64() + 5000;
        while (GetTickCount64() < deadline && pump(nullptr, 50)) {
            if (connection_state() != 0) {
                continue;
            }
            if (!session_id_ || child_id() != session_id_) {
                break;
            }
            const auto info = session_info(session_id_);
            if (!info || info->LogonTime.QuadPart != logon_time_ || info->State == WTSDisconnected) {
                break;
            }
        }
    }
    catch (const std::exception&) {
        // The control or its WTS session may already have disconnected.
    }
    client_.Reset();
}

ChildDesktop::~ChildDesktop()
{
    disconnect();
    if (window_) {
        DestroyWindow(window_);
    }
    if (atl_) {
        FreeLibrary(atl_);
    }
}
} // namespace maa::toolkit::child_session

#endif
