#include "Win32ControlUnitMgr.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <sstream>
#include <thread>

#include "MaaFramework/MaaMsg.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Time.hpp"

#include <tlhelp32.h>

#include "Input/AnchoredTouchInput.h"
#include "Input/BackgroundManagedKeyInput.h"
#include "Input/InterceptionInput.h"
#include "Input/LegacyEventInput.h"
#include "Input/MessageInput.h"
#include "Input/SeizeInput.h"
#include "Screencap/DesktopDupScreencap.h"
#include "Screencap/DesktopDupWindowScreencap.h"
#include "Screencap/FramePoolScreencap.h"
#include "Screencap/FramePoolWithPseudoMinimizeScreencap.h"
#include "Screencap/GdiScreencap.h"
#include "Screencap/HwndUtils.hpp"
#include "Screencap/PrintWindowScreencap.h"
#include "Screencap/PrintWindowWithPseudoMinimizeScreencap.h"
#include "Screencap/ScreenDCScreencap.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
constexpr auto kDesktopCaptureMethods = MaaWin32ScreencapMethod_DXGI_DesktopDup | MaaWin32ScreencapMethod_ScreenDC;

BOOL CALLBACK collect_visible_window(HWND hwnd, LPARAM data)
{
    if (IsWindowVisible(hwnd)) {
        reinterpret_cast<std::vector<HWND>*>(data)->push_back(hwnd);
    }
    return TRUE;
}

bool matches_window(HWND hwnd, const boost::wregex& class_regex, const boost::wregex& title_regex)
{
    wchar_t class_name[256];
    if (!GetClassNameW(hwnd, class_name, ARRAYSIZE(class_name)) || !boost::regex_search(class_name, class_regex)) {
        return false;
    }
    // Read the stored caption. GetWindowTextW can send WM_GETTEXT to a local UI thread waiting for this action.
    wchar_t title[32768];
    const int length = InternalGetWindowText(hwnd, title, ARRAYSIZE(title));
    return boost::regex_search(title, title + length, title_regex);
}

std::optional<HWND> resolve_bind_target(const BindTargetParam& target, const std::atomic_bool& stop)
{
    const auto& selector = target.win32;
    if (selector.method == "Desktop") {
        return HWND { };
    }
    if (selector.class_regex.empty() && selector.window_regex.empty()) {
        LogError << "Window requires class_regex or window_regex";
        return std::nullopt;
    }
    const auto class_regex = regex_valid(to_u16(selector.class_regex));
    const auto title_regex = regex_valid(to_u16(selector.window_regex));
    if (!class_regex || !title_regex) {
        return std::nullopt;
    }

    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(target.bind_timeout);
    do {
        if (stop) {
            return std::nullopt;
        }
        std::vector<HWND> windows;
        EnumWindows(collect_visible_window, reinterpret_cast<LPARAM>(&windows));
        HWND match = nullptr;
        for (HWND hwnd : windows) {
            if (!matches_window(hwnd, *class_regex, *title_regex)) {
                continue;
            }
            if (match) {
                LogError << "Window selector matched multiple windows";
                return std::nullopt;
            }
            match = hwnd;
        }
        if (match) {
            return match;
        }
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + std::chrono::milliseconds(50)));
    } while (Clock::now() < deadline);
    LogError << "Window selector timed out";
    return std::nullopt;
}
} // namespace

Win32ControlUnitMgr::Win32ControlUnitMgr(
    HWND hWnd,
    MaaWin32ScreencapMethod screencap_method,
    MaaWin32InputMethod mouse_method,
    MaaWin32InputMethod keyboard_method)
    : initial_hwnd_(hWnd)
    , hwnd_(hWnd)
    , screencap_method_(screencap_method)
    , capture_methods_(hWnd ? screencap_method : screencap_method & kDesktopCaptureMethods)
    , mouse_method_(mouse_method)
    , keyboard_method_(keyboard_method)
    , background_keyboard_(std::make_shared<BackgroundManagedKeyInput>(hWnd))
{
}

bool Win32ControlUnitMgr::connect()
{
    connected_ = false;
    screencap_.reset();
    mouse_.reset();
    keyboard_.reset();

#ifndef MAA_WIN32_COMPATIBLE
    // 设置 Per-Monitor DPI Aware V2，确保 GetClientRect/GetWindowRect 等 API 返回物理像素。
    // 修复高 DPI 缩放下 PrintWindow/FramePool 等截图方式只能截取部分区域的问题。
    auto prev_ctx = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (prev_ctx) {
        LogInfo << "SetThreadDpiAwarenessContext to PER_MONITOR_AWARE_V2 success" << VAR_VOIDP(prev_ctx);
    }
    else {
        LogWarn << "SetThreadDpiAwarenessContext failed, error:" << GetLastError();
    }
#endif

    if (hwnd_ && !IsWindow(hwnd_)) {
        LogError << "hwnd_ is invalid";
        return false;
    }

    // Without a window, the host is still available for StartApp and BindTarget.
    if ((screencap_method_ && !capture_methods_) || !init_screencap()) {
        connected_ = !hwnd_;
        return connected_;
    }

    if (mouse_method_ == keyboard_method_) {
        mouse_ = make_input(mouse_method_);
        keyboard_ = mouse_;
    }
    else {
        mouse_ = make_input(mouse_method_);
        keyboard_ = make_input(keyboard_method_);
    }

    connected_ = true;
    return true;
}

bool Win32ControlUnitMgr::bind_target(const BindTargetParam& target, const std::atomic_bool& stop)
{
    if (!connected_) {
        return false;
    }
    std::optional<HWND> hwnd;
    try {
        hwnd = resolve_bind_target(target, stop);
    }
    catch (const std::runtime_error& error) {
        LogError << "Window regex search failed" << error.what();
        return false;
    }
    if (!hwnd || stop) {
        return false;
    }
    const auto methods = screencap_method_ & (*hwnd ? ~MaaWin32ScreencapMethod_DXGI_DesktopDup : kDesktopCaptureMethods);
    if (screencap_method_ && !methods) {
        LogError << "No configured screencap method supports this target";
        return false;
    }
    if (*hwnd == hwnd_ && methods == capture_methods_ && connected() && (!methods || screencap_)) {
        return true;
    }

    const HWND previous = hwnd_;
    const auto previous_methods = capture_methods_;
    if (set_target(*hwnd, methods) && (!methods || screencap_) && !stop) {
        return true;
    }
    set_target(previous, previous_methods);
    return false;
}

bool Win32ControlUnitMgr::set_target(HWND hwnd, MaaWin32ScreencapMethod methods)
{
    hwnd_ = hwnd;
    capture_methods_ = methods;
    background_keyboard_ = std::make_shared<BackgroundManagedKeyInput>(hwnd);
    return connect() && (managed_keys_.empty() || background_keyboard_->set_managed_keys({ managed_keys_.begin(), managed_keys_.end() }));
}

std::unordered_map<Win32ControlUnitMgr::ScreencapMethod, std::shared_ptr<ScreencapBase>> Win32ControlUnitMgr::build_screencap_units() const
{
    std::unordered_map<ScreencapMethod, std::shared_ptr<ScreencapBase>> units;

    const auto add = [&](MaaWin32ScreencapMethod flag, ScreencapMethod method, auto factory) {
        if (capture_methods_ & flag) {
            units.emplace(method, factory());
        }
    };

    add(MaaWin32ScreencapMethod_GDI, ScreencapMethod::GDI, [this] { return std::make_shared<GdiScreencap>(hwnd_); });
    add(MaaWin32ScreencapMethod_FramePool, ScreencapMethod::FramePool, [this] {
        return std::make_shared<FramePoolWithPseudoMinimizeScreencap>(hwnd_);
    });
    add(MaaWin32ScreencapMethod_DXGI_DesktopDup, ScreencapMethod::DXGI_DesktopDup, [this] {
        return std::make_shared<DesktopDupScreencap>(hwnd_);
    });
    add(MaaWin32ScreencapMethod_DXGI_DesktopDup_Window, ScreencapMethod::DXGI_DesktopDup_Window, [this] {
        return std::make_shared<DesktopDupWindowScreencap>(hwnd_);
    });
    add(MaaWin32ScreencapMethod_PrintWindow, ScreencapMethod::PrintWindow, [this] {
        return std::make_shared<PrintWindowWithPseudoMinimizeScreencap>(hwnd_);
    });
    add(MaaWin32ScreencapMethod_ScreenDC, ScreencapMethod::ScreenDC, [this] { return std::make_shared<ScreenDCScreencap>(hwnd_); });

    return units;
}

bool Win32ControlUnitMgr::init_screencap()
{
    if (capture_methods_ == MaaWin32ScreencapMethod_None) {
        LogWarn << "No screencap method selected";
        return true;
    }

    auto units = build_screencap_units();
    if (units.empty()) {
        LogError << "No available screencap method to test";
        return false;
    }

    screencap_ = speed_test(units);
    if (!screencap_) {
        LogError << "failed to select screencap method";
        return false;
    }

    return true;
}

std::shared_ptr<InputBase> Win32ControlUnitMgr::make_input(MaaWin32InputMethod method) const
{
    switch (method) {
    case MaaWin32InputMethod_None:
        return nullptr;
    case MaaWin32InputMethod_Seize:
        return std::make_shared<SeizeInput>(hwnd_, false);
    case MaaWin32InputMethod_SendMessage:
        return std::make_shared<MessageInput>(hwnd_, MessageInput::Config { .mode = MessageInput::Mode::SendMessage });
    case MaaWin32InputMethod_PostMessage:
        return std::make_shared<MessageInput>(hwnd_, MessageInput::Config { .mode = MessageInput::Mode::PostMessage });
    case MaaWin32InputMethod_LegacyEvent:
        return std::make_shared<LegacyEventInput>(hwnd_, true);
    case MaaWin32InputMethod_PostThreadMessage:
        LogError << "MaaWin32InputMethod_PostThreadMessage is deprecated and no longer implemented";
        return nullptr;
    case MaaWin32InputMethod_SendMessageWithCursorPos:
        return std::make_shared<MessageInput>(
            hwnd_,
            MessageInput::Config { .mode = MessageInput::Mode::SendMessage, .with_cursor_pos = true, .block_input = true });
    case MaaWin32InputMethod_PostMessageWithCursorPos:
        return std::make_shared<MessageInput>(
            hwnd_,
            MessageInput::Config { .mode = MessageInput::Mode::PostMessage, .with_cursor_pos = true, .block_input = true });
    case MaaWin32InputMethod_SendMessageWithWindowPos:
        return std::make_shared<MessageInput>(
            hwnd_,
            MessageInput::Config {
                .mode = MessageInput::Mode::SendMessage,
                .with_window_pos = true,
                .track_hardware_mouse = false,
                .block_input = false,
            });
    case MaaWin32InputMethod_PostMessageWithWindowPos:
        return std::make_shared<MessageInput>(
            hwnd_,
            MessageInput::Config {
                .mode = MessageInput::Mode::PostMessage,
                .with_window_pos = true,
                .track_hardware_mouse = false,
                .block_input = false,
            });
    case MaaWin32InputMethod_Interception:
        return std::make_shared<InterceptionInput>(hwnd_);
    case MaaWin32InputMethod_AnchoredTouch:
        return std::make_shared<AnchoredTouchInput>(hwnd_);
    default:
        LogError << "Unknown input method: " << static_cast<int>(method);
        return nullptr;
    }
}

std::shared_ptr<ScreencapBase>
    Win32ControlUnitMgr::speed_test(const std::unordered_map<ScreencapMethod, std::shared_ptr<ScreencapBase>>& units) const
{
    LogFunc;

    ScreencapMethod fastest = ScreencapMethod::UnknownYet;
    auto cost = std::chrono::milliseconds::max();

    auto check = [&fastest, &cost](ScreencapMethod method, std::chrono::steady_clock::time_point start) {
        auto duration = duration_since(start);
        if (duration < cost) {
            fastest = method;
            cost = duration;
        }
        LogInfo << VAR(method) << VAR(duration);
    };

    for (auto& [method, unit] : units) {
        LogInfo << "Warming up" << method;
        if (!unit->screencap()) {
            LogWarn << "failed to warm up" << method;
        }

        LogInfo << "Testing" << method;
        auto now = std::chrono::steady_clock::now();
        if (!unit->screencap()) {
            LogWarn << "failed to test" << method;
            continue;
        }
        check(method, now);
    }

    if (fastest == ScreencapMethod::UnknownYet) {
        LogError << "cannot find any method to screencap!";
        return nullptr;
    }

    LogInfo << "The fastest method is" << fastest << VAR(cost);
    return units.at(fastest);
}

bool Win32ControlUnitMgr::connected() const
{
    // 除了检查连接标志，还需要检查窗口是否仍然有效
    if (!connected_) {
        return false;
    }

    if (initial_hwnd_ && hwnd_ && !IsWindow(hwnd_)) {
        return false;
    }

    return true;
}

bool Win32ControlUnitMgr::request_uuid(std::string& uuid)
{
    std::stringstream ss;
    ss << initial_hwnd_;
    uuid = std::move(ss).str();

    return true;
}

MaaControllerFeature Win32ControlUnitMgr::get_features() const
{
    MaaControllerFeature feat = MaaControllerFeature_None;
    if (screencap_method_ == MaaWin32ScreencapMethod_None) {
        feat |= MaaControllerFeature_NoScalingTouchPoints;
    }
    if (mouse_) {
        feat |= mouse_->get_features() & MaaControllerFeature_UseMouseDownAndUpInsteadOfClick;
    }
    if (keyboard_) {
        feat |= keyboard_->get_features() & MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick;
    }
    return feat;
}

bool Win32ControlUnitMgr::start_app(const std::string& intent)
{
    LogFunc << VAR(intent);

    if (intent.empty()) {
        LogError << "intent is empty";
        return false;
    }

    std::wstring cmd = MAA_NS::to_u16(intent);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));

    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        LogInfo << "CreateProcessW succeeded, PID:" << pi.dwProcessId;
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        return true;
    }

    DWORD err = GetLastError();
    if (err != ERROR_ELEVATION_REQUIRED) {
        LogError << "CreateProcessW failed, error:" << err;
        return false;
    }
    LogInfo << "Elevation required. Falling back to ShellExecuteExW...";
    std::wstring file = cmd;
    std::wstring args;
    // Parse
    if (cmd[0] == L'\"') {
        auto pos = cmd.find(L'\"', 1);
        if (pos == std::wstring::npos) {
            LogError << "Mismatched quotes in command, cannot parse file and arguments";
            return false;
        }
        file = cmd.substr(1, pos - 1);
        if (pos + 1 < cmd.length()) {
            args = cmd.substr(pos + 1);
            args.erase(0, args.find_first_not_of(L" \t"));
        }
    }
    else if (auto pos = cmd.find(L' '); pos != std::wstring::npos) {
        file = cmd.substr(0, pos);
        args = cmd.substr(pos + 1);
        args.erase(0, args.find_first_not_of(L" \t"));
    }
    // execute
    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = file.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        LogError << "ShellExecuteExW failed, error:" << GetLastError();
        return false;
    }
    LogInfo << "ShellExecuteExW succeeded.";
    if (sei.hProcess) {
        CloseHandle(sei.hProcess);
    }
    return true;
}

bool Win32ControlUnitMgr::stop_app(const std::string& intent)
{
    LogFunc << VAR(intent);

    if (intent.empty()) {
        if (!hwnd_ || !IsWindow(hwnd_)) {
            LogError << "hwnd_ is invalid and intent is empty";
            return false;
        }

        DWORD processId = 0;
        GetWindowThreadProcessId(hwnd_, &processId);
        if (processId == 0) {
            LogError << "GetWindowThreadProcessId failed, error:" << GetLastError();
            return false;
        }

        HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, processId);
        if (!hProcess) {
            LogError << "OpenProcess failed, error:" << GetLastError();
            return false;
        }

        if (!TerminateProcess(hProcess, 0)) {
            LogError << "TerminateProcess failed, error:" << GetLastError();
            CloseHandle(hProcess);
            return false;
        }

        CloseHandle(hProcess);
        LogInfo << "Process" << processId << "terminated successfully by hwnd";
        return true;
    }

    std::wstring target_exe = MAA_NS::to_u16(intent);
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) {
        LogError << "CreateToolhelp32Snapshot failed, error:" << GetLastError();
        return false;
    }

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    bool terminated_any = false;

    if (!Process32FirstW(hSnap, &pe)) {
        LogError << "Process32FirstW failed, error:" << GetLastError();
        CloseHandle(hSnap);
        return false;
    }

    do {
        if (target_exe != pe.szExeFile) {
            continue;
        }

        HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
        if (!hProcess) {
            LogError << "OpenProcess failed for PID" << pe.th32ProcessID << "error:" << GetLastError();
            continue;
        }

        if (TerminateProcess(hProcess, 0)) {
            LogInfo << "Process" << pe.th32ProcessID << "terminated successfully by intent matching";
            terminated_any = true;
        }
        else {
            LogError << "TerminateProcess failed for PID" << pe.th32ProcessID << "error:" << GetLastError();
        }

        CloseHandle(hProcess);

    } while (Process32NextW(hSnap, &pe));
    CloseHandle(hSnap);

    return terminated_any;
}

bool Win32ControlUnitMgr::screencap(cv::Mat& image)
{
    if (!screencap_) {
        LogError << "screencap_ is null";
        return false;
    }

    auto opt = screencap_->screencap();
    if (!opt) {
        LogError << "failed to screencap";
        return false;
    }

    image = std::move(opt).value();

    return true;
}

bool Win32ControlUnitMgr::click(int x, int y)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    return mouse_->click(x, y);
}

bool Win32ControlUnitMgr::swipe(int x1, int y1, int x2, int y2, int duration)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    return mouse_->swipe(x1, y1, x2, y2, duration);
}

bool Win32ControlUnitMgr::touch_down(int contact, int x, int y, int pressure)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    return mouse_->touch_down(contact, x, y, pressure);
}

bool Win32ControlUnitMgr::touch_move(int contact, int x, int y, int pressure)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    return mouse_->touch_move(contact, x, y, pressure);
}

bool Win32ControlUnitMgr::touch_up(int contact)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    return mouse_->touch_up(contact);
}

bool Win32ControlUnitMgr::relative_move(int dx, int dy)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    auto relative_move_input = std::dynamic_pointer_cast<RelativeMoveInput>(mouse_);
    if (!relative_move_input) {
        LogError << "relative_move is not supported by the current Win32 input method";
        return false;
    }

    return relative_move_input->relative_move(dx, dy);
}

bool Win32ControlUnitMgr::click_key(int key)
{
    if (managed_keys_.contains(key)) {
        if (!background_keyboard_) {
            LogError << "background_keyboard_ is null";
            return false;
        }
        const bool key_down_ok = background_keyboard_->key_down(key);
        const bool key_up_ok = background_keyboard_->key_up(key);
        if (key_down_ok && !key_up_ok) {
            LogError << "Managed key" << VAR(key) << "key_down succeeded but key_up failed; key may remain logically pressed";
        }
        return key_down_ok && key_up_ok;
    }

    if (!keyboard_) {
        LogError << "keyboard_ is null";
        return false;
    }

    return keyboard_->click_key(key);
}

bool Win32ControlUnitMgr::input_text(const std::string& text)
{
    if (!keyboard_) {
        LogError << "keyboard_ is null";
        return false;
    }

    return keyboard_->input_text(text);
}

bool Win32ControlUnitMgr::key_down(int key)
{
    if (managed_keys_.contains(key)) {
        if (!background_keyboard_) {
            LogError << "background_keyboard_ is null";
            return false;
        }
        return background_keyboard_->key_down(key);
    }

    if (!keyboard_) {
        LogError << "keyboard_ is null";
        return false;
    }

    return keyboard_->key_down(key);
}

bool Win32ControlUnitMgr::key_up(int key)
{
    if (managed_keys_.contains(key)) {
        if (!background_keyboard_) {
            LogError << "background_keyboard_ is null";
            return false;
        }
        return background_keyboard_->key_up(key);
    }

    if (!keyboard_) {
        LogError << "keyboard_ is null";
        return false;
    }

    return keyboard_->key_up(key);
}

bool Win32ControlUnitMgr::scroll(int dx, int dy)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    return mouse_->scroll(dx, dy);
}

bool Win32ControlUnitMgr::set_mouse_lock_follow(bool enabled)
{
    if (!mouse_) {
        LogError << "mouse_ is null";
        return false;
    }

    auto message_input = std::dynamic_pointer_cast<MessageInput>(mouse_);
    if (!message_input) {
        LogError << "Mouse lock follow is only supported by MessageInput-based input methods";
        return false;
    }

    return message_input->set_mouse_lock_follow(enabled);
}

bool Win32ControlUnitMgr::set_background_managed_keys_option(const int32_t* keycodes, size_t count)
{
    LogFunc << VAR(count);

    if (!background_keyboard_) {
        LogError << "background_keyboard_ is null";
        return false;
    }

    std::vector<int> keys(keycodes, keycodes + count);
    if (!background_keyboard_->set_managed_keys(keys)) {
        LogError << "set_managed_keys failed";
        return false;
    }

    managed_keys_ = std::unordered_set<int>(keys.begin(), keys.end());
    return true;
}

bool Win32ControlUnitMgr::inactive()
{
    LogFunc;

    if (background_keyboard_) {
        background_keyboard_->inactive();
    }
    if (screencap_) {
        screencap_->inactive();
    }
    if (mouse_) {
        mouse_->inactive();
    }
    if (keyboard_ && keyboard_ != mouse_) {
        keyboard_->inactive();
    }

    return true;
}

json::object Win32ControlUnitMgr::get_info() const
{
    json::object info;
    info["type"] = "win32";
    info["hwnd"] = reinterpret_cast<uint64_t>(hwnd_.load());
    info["screencap_method"] = static_cast<int64_t>(screencap_method_);
    info["mouse_method"] = static_cast<int64_t>(mouse_method_);
    info["keyboard_method"] = static_cast<int64_t>(keyboard_method_);
    return info;
}

MAA_CTRL_UNIT_NS_END
