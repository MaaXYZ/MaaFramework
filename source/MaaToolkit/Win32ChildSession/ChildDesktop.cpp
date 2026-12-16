#ifdef _WIN32

#include "ChildDesktop.h"

#include <ocidl.h>
#include <sddl.h>
#include <shellapi.h>
#include <wrl/implements.h>
#include <wtsapi32.h>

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

MIDL_INTERFACE("336d5562-efa8-482e-8cb3-c5c0fc7a7db6") RdpEvents : IDispatch { };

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

constexpr UINT position_flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
thread_local HWND logon_prompt = nullptr;
thread_local FILETIME logon_started { };

HWND unowned_logon_prompt()
{
    // Elevated RDP clients can get a broker dialog without a GW_OWNER link.
    constexpr auto dialog_class = L"Credential Dialog Xaml Host";
    const auto prompt = FindWindowW(dialog_class, nullptr);
    if (!prompt || !IsWindowVisible(prompt) || GetWindow(prompt, GW_OWNER) || FindWindowExW(nullptr, prompt, dialog_class, nullptr)) {
        return nullptr;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(prompt, &pid);
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    FILETIME created, exited, kernel, user;
    if (!process || !GetProcessTimes(process.get(), &created, &exited, &kernel, &user) || CompareFileTime(&created, &logon_started) < 0) {
        return nullptr;
    }
    wchar_t path[MAX_PATH], system[MAX_PATH];
    DWORD length = ARRAYSIZE(path);
    const auto size = GetSystemDirectoryW(system, ARRAYSIZE(system));
    if (!size || size >= ARRAYSIZE(system) || !QueryFullProcessImageNameW(process.get(), 0, path, &length)
        || _wcsnicmp(system, path, size) != 0 || length <= size || _wcsicmp(path + size, L"\\CredentialUIBroker.exe") != 0) {
        return nullptr;
    }
    return prompt;
}

BOOL CALLBACK raise_logon_prompt(HWND proxy, LPARAM param)
{
    const auto host = reinterpret_cast<HWND>(param);
    if (GetWindow(proxy, GW_OWNER) != host || !IsWindowVisible(proxy)) {
        return TRUE;
    }

    wchar_t name[32];
    RECT rect;
    if (!GetClassNameW(proxy, name, ARRAYSIZE(name)) || wcscmp(name, L"Static") != 0 || !GetWindowRect(proxy, &rect)
        || rect.left != rect.right || rect.top != rect.bottom) {
        return TRUE;
    }

    auto prompt = GetWindow(proxy, GW_ENABLEDPOPUP);
    const bool owned = prompt && prompt != proxy && GetWindow(prompt, GW_OWNER) == proxy;
    if (!owned) {
        prompt = unowned_logon_prompt();
    }
    if (!prompt || !IsWindowVisible(prompt)) {
        return TRUE;
    }

    // For owned prompts, raise our windows in ownership order without activating the hidden canvas.
    if (!(GetWindowLongPtrW(prompt, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        const bool raised = owned ? SetWindowPos(host, HWND_TOPMOST, 0, 0, 0, 0, position_flags)
                                        && SetWindowPos(proxy, HWND_TOPMOST, 0, 0, 0, 0, position_flags)
                                  : SetWindowPos(prompt, HWND_TOPMOST, 0, 0, 0, 0, position_flags);
        if (!raised && logon_prompt != prompt) {
            const auto error = GetLastError();
            LogWarn << "Could not raise the RDP sign-in prompt" << VAR(error);
        }
    }
    // Request activation once. Respect the user's choice if they switch away.
    if (logon_prompt != prompt) {
        logon_prompt = prompt;
        LogInfo << "Check Windows Security for an RDP sign-in prompt";
        if (GetForegroundWindow() != prompt && !SetForegroundWindow(prompt)) {
            LogInfo << "Windows declined foreground activation for the sign-in prompt";
        }
    }
    return FALSE;
}

void reset_logon_prompt(HWND host)
{
    logon_prompt = nullptr;
    if (GetWindowLongPtrW(host, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        SetWindowPos(host, HWND_NOTOPMOST, 0, 0, 0, 0, position_flags);
    }
}

void CALLBACK check_logon_prompt(HWND host, UINT, UINT_PTR, DWORD)
{
    if (logon_prompt && !IsWindowVisible(logon_prompt)) {
        reset_logon_prompt(host);
    }
    EnumThreadWindows(GetCurrentThreadId(), raise_logon_prompt, reinterpret_cast<LPARAM>(host));
}

bool invoke(IDispatch* client, const wchar_t* name, WORD flags, Variant* value = nullptr, Variant* result = nullptr)
{
    DISPID member = 0;
    LPOLESTR member_name = const_cast<wchar_t*>(name);
    if (!check_hr(client->GetIDsOfNames(IID_NULL, &member_name, 1, LOCALE_USER_DEFAULT, &member), "RDP member lookup")) {
        return false;
    }

    DISPID property = DISPID_PROPERTYPUT;
    DISPPARAMS params { };
    if (value) {
        params = { value, &property, 1, 1 };
    }
    return check_hr(client->Invoke(member, IID_NULL, LOCALE_USER_DEFAULT, flags, &params, result, nullptr, nullptr), "RDP invocation");
}

bool set_property(IDispatch* client, const wchar_t* name, Variant value)
{
    return invoke(client, name, DISPATCH_PROPERTYPUT, &value);
}

// Resolve the Windows 8+ functions lazily so unsupported systems can still load MaaToolkit.
template <typename T>
T child_session_api(const char* name)
{
    auto proc = GetProcAddress(GetModuleHandleW(L"wtsapi32.dll"), name);
    if (!check_win32(proc != nullptr, name)) {
        return nullptr;
    }
    return reinterpret_cast<T>(proc);
}

std::optional<DWORD> child_id()
{
    DWORD child = no_session;
    static const auto get_child = child_session_api<BOOL(WINAPI*)(PULONG)>("WTSGetChildSessionId");
    if (!get_child) {
        return std::nullopt;
    }
    if (!get_child(&child) && GetLastError() != ERROR_NOT_FOUND) {
        const auto error = GetLastError();
        LogError << "WTSGetChildSessionId" << VAR(error);
        return std::nullopt;
    }
    return child;
}

HRESULT session_info(DWORD id, WTSINFOW& info, bool wait_for_logon = false)
{
    LPWSTR buffer = nullptr;
    DWORD length = 0;
    if (!WTSQuerySessionInformationW(nullptr, id, WTSSessionInfo, &buffer, &length)) {
        const auto error = GetLastError();
        // The child ID can be published before the signed-in user can query its session.
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_CTX_WINSTATION_NOT_FOUND || (wait_for_logon && error == ERROR_ACCESS_DENIED)) {
            return S_FALSE;
        }
        LogError << "WTSSessionInfo" << VAR(error);
        return HRESULT_FROM_WIN32(error);
    }
    std::unique_ptr<WCHAR, decltype(&WTSFreeMemory)> data(buffer, &WTSFreeMemory);
    if (!data || length < sizeof(WTSINFOW)) {
        LogError << "Incomplete Windows session information";
        return E_FAIL;
    }
    info = *reinterpret_cast<WTSINFOW*>(buffer);
    return S_OK;
}

std::wstring sid_text(PSID sid)
{
    LPWSTR text = nullptr;
    if (!check_win32(ConvertSidToStringSidW(sid, &text), "ConvertSidToStringSid")) {
        return { };
    }
    LocalMemory owned_text(text);
    return text;
}

std::wstring current_account()
{
    HANDLE raw = nullptr;
    if (!check_win32(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw), "Query current account")) {
        return { };
    }
    Handle token(raw);
    DWORD length = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &length);
    if (!check_win32(GetLastError() == ERROR_INSUFFICIENT_BUFFER && length != 0, "Query current SID size")) {
        return { };
    }
    std::vector<BYTE> buffer(length);
    if (!check_win32(GetTokenInformation(token.get(), TokenUser, buffer.data(), length, &length), "Query current SID")) {
        return { };
    }
    return sid_text(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid);
}

std::optional<std::wstring> session_account_name(DWORD id, WTS_INFO_CLASS field)
{
    LPWSTR buffer = nullptr;
    DWORD length = 0;
    if (!check_win32(WTSQuerySessionInformationW(nullptr, id, field, &buffer, &length), "WTS session account")) {
        return std::nullopt;
    }
    std::unique_ptr<WCHAR, decltype(&WTSFreeMemory)> data(buffer, &WTSFreeMemory);
    return data ? std::wstring(data.get()) : std::wstring { };
}

std::optional<std::wstring> user_sid_for_session(DWORD id)
{
    const auto user = session_account_name(id, WTSUserName);
    if (!user || user->empty()) {
        return user;
    }
    const auto domain_name = session_account_name(id, WTSDomainName);
    if (!domain_name) {
        return std::nullopt;
    }
    const auto account = *domain_name + L"\\" + *user;
    DWORD sid_length = 0;
    DWORD domain_length = 0;
    SID_NAME_USE type { };
    LookupAccountNameW(nullptr, account.c_str(), nullptr, &sid_length, nullptr, &domain_length, &type);
    const auto error = GetLastError();
    if (error == ERROR_NONE_MAPPED) {
        return std::wstring { };
    }
    if (error != ERROR_INSUFFICIENT_BUFFER) {
        LogError << "LookupAccountName" << VAR(error);
        return std::nullopt;
    }
    std::vector<BYTE> sid(sid_length);
    std::wstring domain(domain_length, L'\0');
    if (!check_win32(
            LookupAccountNameW(nullptr, account.c_str(), sid.data(), &sid_length, domain.data(), &domain_length, &type),
            "LookupAccountName")) {
        return std::nullopt;
    }
    auto text = sid_text(sid.data());
    if (text.empty()) {
        return std::nullopt;
    }
    return text;
}

bool enable_sessions_with_elevation(const std::filesystem::path& provider, DWORD error)
{
    if (error != ERROR_ACCESS_DENIED && error != ERROR_PRIVILEGE_NOT_HELD && error != ERROR_ELEVATION_REQUIRED) {
        LogError << "WTSEnableChildSessions" << VAR(error);
        return false;
    }
    SHELLEXECUTEINFOW launch { sizeof(launch) };
    launch.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    launch.lpVerb = L"runas";
    const auto directory = provider.parent_path();
    launch.lpDirectory = directory.c_str();
    launch.lpFile = provider.c_str();
    launch.lpParameters = L"--enable-child-sessions";
    launch.nShow = SW_HIDE;
    if (!check_win32(ShellExecuteExW(&launch), "Authorize Windows child sessions")) {
        return false;
    }
    Handle helper(launch.hProcess);
    DWORD status = 1;
    if (WaitForSingleObject(helper.get(), 30000) != WAIT_OBJECT_0 || !GetExitCodeProcess(helper.get(), &status) || status != 0) {
        LogError << "Windows could not enable child sessions";
        return false;
    }
    return true;
}

bool enable_sessions(const std::filesystem::path& provider)
{
    LogFunc;
    BOOL enabled = FALSE;
    static const auto is_enabled = child_session_api<BOOL(WINAPI*)(PBOOL)>("WTSIsChildSessionsEnabled");
    static const auto enable = child_session_api<BOOL(WINAPI*)(BOOL)>("WTSEnableChildSessions");
    if (!is_enabled || !check_win32(is_enabled(&enabled), "WTSIsChildSessionsEnabled")) {
        return false;
    }
    if (enabled) {
        return true;
    }
    if (!enable || (!enable(TRUE) && !enable_sessions_with_elevation(provider, GetLastError()))) {
        return false;
    }
    if (!check_win32(is_enabled(&enabled), "WTSIsChildSessionsEnabled")) {
        return false;
    }
    if (!enabled) {
        LogError << "Windows child sessions are still disabled after enabling them";
        return false;
    }
    return true;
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

} // namespace

std::optional<LONGLONG> ChildDesktop::reusable_logon(DWORD parent, DWORD previous) const
{
    if (previous == no_session) {
        return 0;
    }
    // WTS can retain a child ID after an interrupted sign-in even though the session is gone.
    WTSINFOW info { };
    const auto status = session_info(previous, info);
    if (FAILED(status)) {
        return std::nullopt;
    }
    if (status == S_FALSE) {
        return 0;
    }
    const auto logon = info.LogonTime.QuadPart;
    if (info.State != WTSDisconnected || !logon || saved_logon(marker_name(parent, previous)) != logon
        || user_sid_for_session(previous) != user_sid_) {
        LogError << "An existing child desktop is active or belongs to another client";
        return std::nullopt;
    }
    return logon;
}

bool ChildDesktop::configure_client(IUnknown* control)
{
    ComPtr<ExtendedSettings> extended;
    if (!check_hr(
            control->QueryInterface(extended_settings_iid, reinterpret_cast<void**>(extended.GetAddressOf())),
            "IMsRdpExtendedSettings")) {
        return false;
    }
    Variant enabled(true);
    Variant property(L"ConnectToChildSession");
    Variant mode;
    if (!check_hr(extended->put_Property(property.bstrVal, &enabled), "Set ConnectToChildSession")
        || !check_hr(extended->get_Property(property.bstrVal, &mode), "Read ConnectToChildSession")) {
        return false;
    }
    if (mode.vt != VT_BOOL || mode.boolVal == VARIANT_FALSE) {
        LogError << "RDP control did not enable child-session mode";
        return false;
    }
    // Seize moves the child cursor. The hidden RDP client must not mirror that move onto the parent desktop.
    if (!check_hr(
            extended->put_Property(Variant(L"IgnoreServerGeneratedMouseMoves").bstrVal, &enabled),
            "Set IgnoreServerGeneratedMouseMoves")
        || !check_hr(control->QueryInterface(IID_PPV_ARGS(&client_)), "RDP ActiveX IDispatch")
        || !set_property(client_.Get(), L"Server", Variant(L"localhost"))
        || !set_property(client_.Get(), L"DesktopWidth", Variant(desktop_width))
        || !set_property(client_.Get(), L"DesktopHeight", Variant(desktop_height))
        || !set_property(client_.Get(), L"ColorDepth", Variant(32L))) {
        return false;
    }

    Variant advanced;
    if (!invoke(client_.Get(), L"AdvancedSettings8", DISPATCH_PROPERTYGET, nullptr, &advanced)) {
        return false;
    }
    if (advanced.vt != VT_DISPATCH || !advanced.pdispVal) {
        LogError << "RDP advanced settings unavailable";
        return false;
    }
    return set_property(advanced.pdispVal, L"EnableCredSspSupport", Variant(true))
           && set_property(advanced.pdispVal, L"EnableAutoReconnect", Variant(false))
           && set_property(advanced.pdispVal, L"RedirectClipboard", Variant(false))
           && set_property(advanced.pdispVal, L"RedirectDrives", Variant(false));
}

bool pump(HANDLE stop, DWORD timeout)
{
    if (!check_win32(
            MsgWaitForMultipleObjectsEx(stop ? 1 : 0, stop ? &stop : nullptr, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE) != WAIT_FAILED,
            "RDP message pump")) {
        return false;
    }
    MSG msg { };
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

std::optional<short> ChildDesktop::connection_state() const
{
    Variant state;
    if (!client_ || !invoke(client_.Get(), L"Connected", DISPATCH_PROPERTYGET, nullptr, &state)) {
        return std::nullopt;
    }
    if (state.vt != VT_I2) {
        LogError << "RDP control returned an invalid connection state";
        return std::nullopt;
    }
    return state.iVal;
}

bool ChildDesktop::connected() const
{
    return connection_state() == 1;
}

bool ChildDesktop::verify_session() const
{
    if (!connected() || child_id() != session_id_) {
        LogError << "The RDP child desktop has disconnected";
        return false;
    }
    WTSINFOW info { };
    if (session_info(session_id_, info) != S_OK || info.State != WTSActive || info.LogonTime.QuadPart != logon_time_) {
        LogError << "The RDP child desktop changed during Provider launch";
        return false;
    }
    return true;
}

bool ChildDesktop::connect(const std::filesystem::path& provider, HANDLE stop)
{
    // Named-object lifetime, rather than mutex ownership, also covers two calls from the same thread.
    reservation_.reset(CreateMutexW(nullptr, FALSE, L"Global\\MaaFramework.Win32ChildSession"));
    const auto reservation_error = GetLastError();
    if (!check_win32(reservation_ != nullptr, "Reserve child session")) {
        return false;
    }
    if (reservation_error == ERROR_ALREADY_EXISTS) {
        LogError << "Another Toolkit client owns the child session";
        return false;
    }

    DWORD parent = no_session;
    if (!check_win32(ProcessIdToSessionId(GetCurrentProcessId(), &parent), "Parent session ID")) {
        return false;
    }
    LogInfo << "Opening RDP child desktop" << VAR(parent);
    if (parent == 0) {
        LogError << "RDP child desktops require an interactive Windows session";
        return false;
    }
    user_sid_ = current_account();
    if (user_sid_.empty() || user_sid_for_session(parent) != user_sid_) {
        LogError << "The caller must be signed in as the desktop owner";
        return false;
    }
    if (!enable_sessions(provider)) {
        return false;
    }
    const auto previous = child_id();
    if (!previous) {
        return false;
    }
    if (previous == parent) {
        LogError << "The child desktop must be separate from the parent";
        return false;
    }
    const auto previous_logon = reusable_logon(parent, *previous);
    if (!previous_logon) {
        return false;
    }

    return create_client() && wait_for_logon(stop, parent, *previous, *previous_logon);
}

bool ChildDesktop::create_client()
{
    LogInfo << "Creating RDP ActiveX control";
    atl_ = LoadLibraryExW(L"atl.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!check_win32(atl_ != nullptr, "Load Windows ActiveX host")) {
        return false;
    }
    using Init = BOOL(WINAPI*)();
    using GetControl = HRESULT(WINAPI*)(HWND, IUnknown**);
    auto init = reinterpret_cast<Init>(GetProcAddress(atl_, "AtlAxWinInit"));
    auto get_control = reinterpret_cast<GetControl>(GetProcAddress(atl_, "AtlAxGetControl"));
    if (!init || !get_control || !init()) {
        LogError << "Windows ActiveX hosting unavailable";
        return false;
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
    if (!check_win32(window_ != nullptr, "Create RDP ActiveX window")) {
        return false;
    }
    ComPtr<IUnknown> control;
    return check_hr(get_control(window_, &control), "Get RDP ActiveX control") && configure_client(control.Get());
}

bool ChildDesktop::wait_for_logon(HANDLE stop, DWORD parent, DWORD previous, LONGLONG previous_logon)
{
    ComPtr<IConnectionPointContainer> container;
    ComPtr<IConnectionPoint> events;
    if (!check_hr(client_.As(&container), "Get RDP event source")
        || !check_hr(container->FindConnectionPoint(__uuidof(RdpEvents), &events), "Find RDP logon events")) {
        return false;
    }
    auto logon_events = wrl::Make<LogonEvents>();
    if (!logon_events) {
        LogError << "Could not allocate RDP logon event handler";
        return false;
    }
    DWORD cookie = 0;
    if (!check_hr(events->Advise(logon_events.Get(), &cookie), "Subscribe to RDP logon")) {
        return false;
    }
    OnScopeLeave([&] { events->Unadvise(cookie); });

    // ActiveX can enter a modal loop during sign-in, suspending our connection-state polling.
    const auto timer = SetTimer(window_, reinterpret_cast<UINT_PTR>(this), 200, check_logon_prompt);
    if (!timer) {
        const auto error = GetLastError();
        LogWarn << "Could not monitor RDP sign-in prompts" << VAR(error);
    }
    OnScopeLeave([&] {
        if (timer) {
            KillTimer(window_, timer);
            reset_logon_prompt(window_);
        }
    });

    LogInfo << "Connecting to RDP child desktop";
    GetSystemTimeAsFileTime(&logon_started);
    if (!invoke(client_.Get(), L"Connect", DISPATCH_METHOD)) {
        return false;
    }

    auto initial_state = connection_state();
    if (!initial_state) {
        return false;
    }
    auto last_state = *initial_state;
    LogInfo << "RDP connection request submitted" << VAR(last_state);
    auto ready_deadline = GetTickCount64() + 60000;
    while (pump(stop, 100)) {
        const auto current = connection_state();
        if (!current) {
            return false;
        }
        const auto state = *current;
        if (state == 0 && last_state != 0) {
            Variant reason;
            if (invoke(client_.Get(), L"ExtendedDisconnectReason", DISPATCH_PROPERTYGET, nullptr, &reason)
                && check_hr(VariantChangeType(&reason, &reason, 0, VT_I4), "RDP extended disconnect reason")) {
                LogError << "RDP disconnected during sign-in" << VAR(reason.lVal);
            }
            return false;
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
        const auto status = verify_logon(parent, previous, previous_logon, logon_started);
        if (status != S_FALSE) {
            return status == S_OK;
        }
    }
    LogWarn << "Stopped waiting for an active RDP child desktop" << VAR(last_state) << VAR(logon_events->logged_on);
    return false;
}

// S_FALSE means WTS has not published the signed-in child yet.
HRESULT ChildDesktop::verify_logon(DWORD parent, DWORD previous, LONGLONG previous_logon, const FILETIME& started)
{
    const auto child_result = child_id();
    if (!child_result) {
        return E_FAIL;
    }
    const auto child = *child_result;
    if (child == no_session || !child || child == parent) {
        return S_FALSE;
    }
    WTSINFOW info { };
    const auto query = session_info(child, info, true);
    if (query != S_OK) {
        return query;
    }
    if (info.State != WTSActive || !info.LogonTime.QuadPart) {
        return S_FALSE;
    }
    const auto logon = info.LogonTime;
    const FILETIME logged_on { logon.LowPart, static_cast<DWORD>(logon.HighPart) };
    const bool expected_logon =
        previous_logon ? previous == child && previous_logon == logon.QuadPart : CompareFileTime(&logged_on, &started) >= 0;
    if (!expected_logon) {
        LogError << "Child desktop identity changed";
        return E_FAIL;
    }
    const auto sid = user_sid_for_session(child);
    if (!sid) {
        return E_FAIL;
    }
    if (sid->empty()) {
        // WTS can report an active session before its logon account is available.
        return S_FALSE;
    }
    if (sid != user_sid_) {
        LogError << "Child desktop belongs to a different account";
        return E_FAIL;
    }
    const auto name = marker_name(parent, child);
    const auto status = RegSetKeyValueW(HKEY_CURRENT_USER, registry_key, name.c_str(), REG_QWORD, &info.LogonTime, sizeof(info.LogonTime));
    if (status != ERROR_SUCCESS) {
        LogError << "Remember child desktop logon" << VAR(status);
        return E_FAIL;
    }
    session_id_ = child;
    logon_time_ = info.LogonTime.QuadPart;
    LogInfo << "Connected to RDP child desktop" << VAR(child);
    return S_OK;
}

void ChildDesktop::disconnect()
{
    if (!client_) {
        return;
    }
    // Disconnect this specific client, never a numeric WTS ID which may have been reused.
    const auto state = connection_state();
    if (!state || (*state != 0 && !invoke(client_.Get(), L"Disconnect", DISPATCH_METHOD))) {
        return;
    }
    // Disconnect is asynchronous even when startup failed before recording a session ID.
    const auto deadline = GetTickCount64() + 5000;
    while (GetTickCount64() < deadline && pump(nullptr, 50)) {
        const auto current = connection_state();
        if (!current) {
            break;
        }
        if (*current != 0) {
            continue;
        }
        WTSINFOW info { };
        if (!session_id_ || child_id() != session_id_ || session_info(session_id_, info) != S_OK || info.LogonTime.QuadPart != logon_time_
            || info.State == WTSDisconnected) {
            break;
        }
    }
}

ChildDesktop::~ChildDesktop()
{
    disconnect();
    client_.Reset();
    if (window_) {
        DestroyWindow(window_);
    }
    if (atl_) {
        FreeLibrary(atl_);
    }
}
} // namespace maa::toolkit::child_session

#endif
