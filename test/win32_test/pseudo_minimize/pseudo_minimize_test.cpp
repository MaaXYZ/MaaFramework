#include "Screencap/PseudoMinimizeHelper.h"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace
{
using MaaNS::CtrlUnitNs::PseudoMinimizeHelper;
using MaaNS::CtrlUnitNs::WindowState;

void check(bool ok, const char* scenario)
{
    if (!ok) {
        std::cerr << "FAILED: " << scenario << '\n';
        std::exit(1);
    }
}

void minimize(HWND hwnd, PseudoMinimizeHelper& helper)
{
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    check(IsIconic(hwnd), "fixture minimized");
    helper.begin_capture();
    check(!IsIconic(hwnd), "capture window restored");
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    check((style & WS_EX_LAYERED) != 0, "layered window");
    BYTE alpha = 255;
    DWORD flags = 0;
    check(GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0, "invisible during capture");
}

// Simulate HWND reuse without depending on the OS recycling a particular value.
int CALLBACK find_marker(HWND, LPWSTR name, HANDLE, ULONG_PTR out)
{
    if (!IS_INTRESOURCE(name) && std::wstring_view(name).starts_with(L"MaaFramework.PseudoMinimize.")) {
        *reinterpret_cast<std::wstring*>(out) = name;
        return FALSE;
    }
    return TRUE;
}

void replaced_window(HWND hwnd)
{
    PseudoMinimizeHelper old(hwnd);
    old.start();
    minimize(hwnd, old);
    std::wstring marker;
    EnumPropsExW(hwnd, find_marker, reinterpret_cast<LPARAM>(&marker));
    check(!marker.empty() && RemovePropW(hwnd, marker.c_str()), "drop window identity");
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    old.stop();
    check(!IsIconic(hwnd) && GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "stale helper changed replacement window");
    check(WindowState::acquire(hwnd)->current(), "replacement has a fresh identity");
}

LONG_PTR read_style(HWND hwnd)
{
    return GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
}

bool hidden_for_capture(HWND hwnd)
{
    BYTE alpha = 255;
    DWORD flags = 0;
    return !IsIconic(hwnd) && GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) && alpha == 0 && (flags & LWA_ALPHA);
}

void touch_handoff(HWND hwnd, bool native, bool held)
{
    const LONG_PTR initial = read_style(hwnd);
    // A native layer may have the same neutral attributes as a temporary touch layer.
    const COLORREF key = native && held ? RGB(80, 51, 93) : 0;
    const BYTE alpha = native && held ? 157 : 255;
    const DWORD flags = native && held ? (LWA_ALPHA | LWA_COLORKEY) : LWA_ALPHA;
    bool owned = false;
    auto touch = WindowState::acquire(hwnd);
    if (native) {
        check(SetLayeredWindowAttributes(hwnd, key, alpha, flags), "prepare native layer");
    }
    // Exercise the same layer lifetime as AnchoredTouchInput without injecting a pointer.
    check(
        touch->try_change([&] { return touch->prepare_touch_layer(initial, owned) && SetLayeredWindowAttributes(hwnd, key, 1, flags); }),
        "prepare touch layer");
    check(owned != native, "only the added layer is owned by touch");
    if (!held) {
        check(SetLayeredWindowAttributes(hwnd, key, alpha, flags), "touch released before capture");
    }

    const bool suppressed = held && (initial & WS_EX_TRANSPARENT);
    if (suppressed) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, read_style(hwnd) & ~static_cast<LONG_PTR>(WS_EX_TRANSPARENT));
    }

    PseudoMinimizeHelper capture(hwnd);
    capture.start();
    minimize(hwnd, capture);
    touch->cleanup([touch, held, owned, key, alpha, flags, suppressed] {
        if (held) {
            check(!touch->release_touch(1, key ^ 1, alpha, flags, false), "unrelated color key rejected");
            check(touch->release_touch(1, key, alpha, flags, suppressed), "return held touch to snapshot");
        }
        if (owned) {
            check(touch->release_touch_layer(), "transfer layer cleanup to capture");
        }
    });
    touch.reset();
    check(hidden_for_capture(hwnd), "touch destruction did not expose capture");
    capture.stop();
    check(IsIconic(hwnd) && read_style(hwnd) == initial, "temporary layer removed after touch exit");
    if (native) {
        BYTE restored_alpha = 0;
        DWORD restored_flags = 0;
        COLORREF restored_key = 0;
        check(
            GetLayeredWindowAttributes(hwnd, &restored_key, &restored_alpha, &restored_flags) && restored_alpha == alpha
                && (!(flags & LWA_COLORKEY) || restored_key == key) && restored_flags == flags,
            "native layer attributes restored");
    }
}

void shared_touch_layer(HWND hwnd)
{
    auto touch = WindowState::acquire(hwnd);
    const auto style = read_style(hwnd);
    bool first = false;
    bool second = false;
    check(
        touch->try_change([&] { return touch->prepare_touch_layer(style, first) && touch->prepare_touch_layer(read_style(hwnd), second); }),
        "share a temporary layer");
    check(first && second, "two temporary layer holders");
    touch->cleanup([&] {
        check(touch->release_touch_layer() && (read_style(hwnd) & WS_EX_LAYERED), "first release leaves layer in use");
        check(touch->release_touch_layer() && read_style(hwnd) == style, "last release removes temporary layer");
    });
}

void external_layer_change(HWND hwnd)
{
    auto window = WindowState::acquire(hwnd);
    const auto style = read_style(hwnd);
    bool temporary = false;
    check(window->try_change([&] { return window->prepare_touch_layer(style, temporary); }), "borrow for external change");
    check(temporary && SetLayeredWindowAttributes(hwnd, 0, 67, LWA_ALPHA), "external owner changes opacity");
    window->cleanup([&] { check(window->release_touch_layer(), "return transferred style"); });
    BYTE alpha = 0;
    check(GetLayeredWindowAttributes(hwnd, nullptr, &alpha, nullptr) && alpha == 67, "preserve external layer");
    bool next = false;
    check(window->try_change([&] { return window->prepare_touch_layer(read_style(hwnd), next); }), "read external layer");
    check(!next, "do not inherit stale layer ownership");
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style);
}

void wait_and_dispatch(HANDLE event)
{
    const auto start = GetTickCount64();
    while (WaitForSingleObject(event, 0) == WAIT_TIMEOUT) {
        const auto result = MsgWaitForMultipleObjectsEx(1, &event, 1500, QS_SENDMESSAGE, MWMO_INPUTAVAILABLE);
        check(result == WAIT_OBJECT_0 || result == WAIT_OBJECT_0 + 1, "synchronous window dispatch");
        MSG message {};
        PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        check(GetTickCount64() - start < 2000, "worker completed in time");
    }
}

unsigned sent_styles = 0;
bool watch_restore = false;
bool exposed = false;

LRESULT CALLBACK fixture_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    if (msg == WM_STYLECHANGING && wparam == static_cast<WPARAM>(GWL_EXSTYLE)) {
        if (InSendMessageEx(nullptr) & ISMEX_SEND) {
            ++sent_styles;
        }
        const auto& change = *reinterpret_cast<const STYLESTRUCT*>(lparam);
        if (watch_restore && (change.styleOld & WS_EX_LAYERED) && !(change.styleNew & WS_EX_LAYERED) && !IsIconic(hwnd)) {
            exposed = true;
        }
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void wait_for_sent_message(HANDLE done = nullptr)
{
    // MsgWaitForMultipleObjectsEx can also wake for system events. Check
    // that a send is actually pending without dispatching it.
    const auto start = GetTickCount64();
    const DWORD count = done ? 1 : 0;
    do {
        const auto result = MsgWaitForMultipleObjectsEx(count, done ? &done : nullptr, 1500, QS_SENDMESSAGE, MWMO_INPUTAVAILABLE);
        check(result == WAIT_OBJECT_0 + count && GetTickCount64() - start < 2000, "waiting for synchronous window call");
    } while (!(GetQueueStatus(QS_SENDMESSAGE) & PM_QS_SENDMESSAGE));
}

void stop_before_dispatch(HWND hwnd, bool cancel_owner)
{
    const auto style = read_style(hwnd);
    PseudoMinimizeHelper first(hwnd);
    PseudoMinimizeHelper second(hwnd);
    first.start();
    second.start();
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    check(IsIconic(hwnd), "fixture minimized");
    auto desktop = GetThreadDesktop(GetCurrentThreadId());
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE begin = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    check(done && ready && begin, "capture events");
    bool captured = false;
    std::thread worker([&] {
        check(SetThreadDesktop(desktop), "worker desktop");
        SetEvent(ready);
        check(WaitForSingleObject(begin, 2500) == WAIT_OBJECT_0, "capture start");
        {
            auto frame = second.begin_capture();
            captured = static_cast<bool>(frame);
        }
        SetEvent(done);
    });

    // Finish desktop setup before arming the test. No more messages are
    // dispatched until stop() returns.
    wait_and_dispatch(ready);
    MSG message {};
    PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    const auto initial_messages = sent_styles;
    SetEvent(begin);
    wait_for_sent_message(done);
    std::cout << "QS_SENDMESSAGE pending, stopping " << (cancel_owner ? "owner" : "other") << std::endl;
    auto start = GetTickCount64();
    (cancel_owner ? second : first).stop();
    auto elapsed = GetTickCount64() - start;
    check(elapsed < 1000, "stop completed in time");
    check(WaitForSingleObject(done, 0) == WAIT_TIMEOUT, "worker blocked until dispatch");
    check(sent_styles == initial_messages, "stop must not dispatch another worker's style change");
    std::cout << "stop returned before dispatch in " << elapsed << " ms" << std::endl;

    wait_and_dispatch(done);
    worker.join();
    CloseHandle(begin);
    CloseHandle(ready);
    CloseHandle(done);
    check(sent_styles > initial_messages, "fixture received the synchronous style change");
    check(captured != cancel_owner, "cancel only the stopped generation");
    if (!cancel_owner) {
        check(hidden_for_capture(hwnd), "other controller still owns the hidden window");
    }
    second.stop();
    first.stop();
    check(IsIconic(hwnd) && read_style(hwnd) == style, "no stale state after stop");
}

void overlapping_captures(HWND hwnd)
{
    const auto style = read_style(hwnd);
    PseudoMinimizeHelper first(hwnd);
    PseudoMinimizeHelper second(hwnd);
    first.start();
    second.start();
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);

    HANDLE started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE finish = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    check(started && finish && done, "frame events");
    auto desktop = GetThreadDesktop(GetCurrentThreadId());
    std::thread worker;
    {
        auto frame = first.begin_capture();
        check(frame && hidden_for_capture(hwnd), "first active capture");
        worker = std::thread([&] {
            check(SetThreadDesktop(desktop), "worker desktop");
            {
                auto other = second.begin_capture();
                check(static_cast<bool>(other), "second active capture");
                SetEvent(started);
                check(WaitForSingleObject(finish, 2500) == WAIT_OBJECT_0, "hold second frame");
            }
            SetEvent(done);
        });
        wait_and_dispatch(started);
        first.stop();
        check(hidden_for_capture(hwnd), "hidden after stop with two active frames");
    }
    check(hidden_for_capture(hwnd), "still hidden with second frame active");
    watch_restore = true;
    SetEvent(finish);
    wait_and_dispatch(done);
    watch_restore = false;
    check(!exposed, "window must be minimized before removing the transparent layer");
    worker.join();
    CloseHandle(started);
    CloseHandle(finish);
    CloseHandle(done);
    check(IsIconic(hwnd) && read_style(hwnd) == style, "restored after last frame");
}

void last_frame_outlives_helper(HWND hwnd)
{
    const auto style = read_style(hwnd);
    auto controller = std::make_unique<PseudoMinimizeHelper>(hwnd);
    controller->start();
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    {
        auto frame = controller->begin_capture();
        check(static_cast<bool>(frame), "last frame");
        controller.reset();
        check(hidden_for_capture(hwnd), "frame retains the window state");
    }
    check(IsIconic(hwnd) && read_style(hwnd) == style, "frame completed after owner destruction");
}

void two_controllers(HWND hwnd)
{
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    PseudoMinimizeHelper first(hwnd);
    first.start();
    minimize(hwnd, first);

    PseudoMinimizeHelper second(hwnd);
    second.start();
    first.revert_pseudo_minimize();
    check(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "first controller restored original style");

    minimize(hwnd, second);
    second.revert_pseudo_minimize();
    const auto restored = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    std::cout << "Original style " << std::hex << style << ", after second controller " << restored << std::dec << '\n';
    check(restored == style, "second controller did not restore temporary transparency");

    // Touch input may remove its own temporary styles before the capture ends.
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_APPWINDOW);
    minimize(hwnd, first);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~static_cast<LONG_PTR>(WS_EX_APPWINDOW));
    first.revert_pseudo_minimize();
    check(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "capture restored a released activation style");

    minimize(hwnd, first);
    {
        auto frame = second.begin_capture();
        first.revert_pseudo_minimize();
        check(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED, "window exposed during a second capture");
    }
    check(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "a warm-up frame held the window after returning");

    // A previously hidden window may be minimized again after another module
    // changed the layer. A stale snapshot does not mean it is safe to show.
    minimize(hwnd, first);
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    check(SetLayeredWindowAttributes(hwnd, 0, 88, LWA_ALPHA), "change hidden layer while minimized");
    check(!second.begin_capture() && IsIconic(hwnd), "do not expose a reconfigured minimized window");
    first.revert_pseudo_minimize();

    minimize(hwnd, first);
    minimize(hwnd, first);
    minimize(hwnd, second);
    first.stop();
    check(!IsIconic(hwnd) && second.is_pseudo_minimized(), "stopping one controller interrupted another capture");
    second.stop();
    check(IsIconic(hwnd) && GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "last stop restores the original style and minimizes");
}

// Some service desktops report a redraw error even after changing the alpha.
// Observe the actual write. Also force a partial failure on interactive desktops.
std::atomic_int writes = 0;
std::atomic_bool reject_restore = false;
bool reject_hide = false;
bool hidden = false;

BOOL WINAPI set_layer(HWND hwnd, COLORREF key, BYTE alpha, DWORD flags)
{
    if (++writes > 1) {
        if (reject_restore) {
            SetLastError(ERROR_GEN_FAILURE);
            return FALSE;
        }
        return SetLayeredWindowAttributes(hwnd, key, alpha, flags);
    }

    check((flags & LWA_ALPHA) && alpha == 0, "attempted to hide the layered window");
    hidden = SetLayeredWindowAttributes(hwnd, key, alpha, flags) != FALSE;
    if (reject_hide) {
        hidden = false;
        SetLastError(ERROR_GEN_FAILURE);
    }
    return hidden;
}

void stop_during_monitor_retry(HWND hwnd)
{
    constexpr COLORREF key = RGB(6, 23, 79);
    constexpr DWORD flags = LWA_COLORKEY | LWA_ALPHA;
    writes = 0;
    reject_hide = true;
    reject_restore = true;
    PseudoMinimizeHelper helper(hwnd, set_layer);
    helper.start();
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    check(SetLayeredWindowAttributes(hwnd, key, 147, flags), "monitor initial attributes");
    check(!helper.begin_capture(), "first hide and restore failed");
    reject_restore = false;

    // The monitor retries the failed rollback in the background. It needs
    // the window thread to finish sending WM_STYLECHANGING before it can exit.
    wait_for_sent_message();
    auto start = GetTickCount64();
    helper.stop();
    check(GetTickCount64() - start < 1000, "stop during monitor retry");
    BYTE alpha = 0;
    check(GetLayeredWindowAttributes(hwnd, nullptr, &alpha, nullptr) && alpha == 147, "monitor rollback completed");
}

void layered_window(HWND hwnd, BYTE alpha, bool force_failure)
{
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    check((style & WS_EX_TRANSPARENT) && (style & WS_EX_LAYERED), "original layered window is click-through");
    constexpr COLORREF key = RGB(10, 20, 30);
    constexpr DWORD flags = LWA_COLORKEY | LWA_ALPHA;
    writes = 0;
    reject_hide = force_failure;
    reject_restore = force_failure;
    PseudoMinimizeHelper helper(hwnd, set_layer);
    helper.start();
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    check(IsIconic(hwnd), "layered fixture minimized");
    check(SetLayeredWindowAttributes(hwnd, key, alpha, flags), "set original layered attributes");

    helper.begin_capture();
    check(writes > 0, "helper attempted the layered update");
    if (hidden) {
        check(helper.is_pseudo_minimized() && !IsIconic(hwnd), "layered window restored for capture");
        BYTE hidden_alpha = 255;
        DWORD hidden_flags = 0;
        check(
            GetLayeredWindowAttributes(hwnd, nullptr, &hidden_alpha, &hidden_flags) && (hidden_flags & LWA_ALPHA) && hidden_alpha == 0,
            "layered window hidden during capture");
        helper.revert_pseudo_minimize();
    }
    else {
        check(!helper.is_pseudo_minimized() && IsIconic(hwnd) && writes >= 2, "rollback attempted after failed update");
        if (force_failure) {
            BYTE actual = 255;
            check(GetLayeredWindowAttributes(hwnd, nullptr, &actual, nullptr) && actual == 0, "first rollback was blocked");
            reject_restore = false;
            helper.revert_pseudo_minimize();
        }
    }
    check(GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "transparent style preserved");
    COLORREF actual_key = 0;
    BYTE actual_alpha = 0;
    DWORD actual_flags = 0;
    check(GetLayeredWindowAttributes(hwnd, &actual_key, &actual_alpha, &actual_flags), "read restored layered attributes");
    check(actual_key == key && actual_alpha == alpha && actual_flags == flags, "original key, alpha and flags preserved");
}
}

void test_on_window_thread(HDESK desktop)
{
    check(SetThreadDesktop(desktop), "bind isolated test desktop");
    WNDCLASSW wc {};
    wc.lpfnWndProc = fixture_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"MaaPseudoMinimizeTest";
    check(RegisterClassW(&wc) != 0, "register fixture class");
    for (auto [alpha, force_failure] : { std::pair { -1, false }, { 123, false }, { 0, false }, { 123, true } }) {
        DWORD style = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
        if (alpha >= 0) {
            style |= WS_EX_LAYERED | WS_EX_TRANSPARENT;
        }
        HWND hwnd = CreateWindowExW(
            style,
            wc.lpszClassName,
            L"Maa pseudo-minimize test",
            WS_OVERLAPPEDWINDOW,
            -320,
            -200,
            160,
            100,
            nullptr,
            nullptr,
            wc.hInstance,
            nullptr);
        check(hwnd != nullptr, "create owned fixture");
        if (alpha < 0) {
            shared_touch_layer(hwnd);
            external_layer_change(hwnd);
            const auto style_before_touch = read_style(hwnd);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style_before_touch | WS_EX_TRANSPARENT);
            check((read_style(hwnd) & WS_EX_TRANSPARENT) != 0, "fixture originally click-through");
            shared_touch_layer(hwnd);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style_before_touch);
            touch_handoff(hwnd, false, false);
            touch_handoff(hwnd, false, true);
            stop_before_dispatch(hwnd, false);
            stop_before_dispatch(hwnd, true);
            overlapping_captures(hwnd);
            last_frame_outlives_helper(hwnd);
            two_controllers(hwnd);
            replaced_window(hwnd);
        }
        else {
            touch_handoff(hwnd, true, false);
            touch_handoff(hwnd, true, true);
            layered_window(hwnd, static_cast<BYTE>(alpha), force_failure);
            if (force_failure) {
                stop_during_monitor_retry(hwnd);
            }
        }
        check(DestroyWindow(hwnd), "destroy owned fixture");
    }
    check(UnregisterClassW(wc.lpszClassName, wc.hInstance), "unregister fixture class");
}

int main()
{
    const auto name = L"MaaPseudoMinimize-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    HDESK desktop = CreateDesktopW(
        name.c_str(),
        nullptr,
        nullptr,
        0,
        DESKTOP_READOBJECTS | DESKTOP_WRITEOBJECTS | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE,
        nullptr);
    check(desktop != nullptr, "create inactive desktop");

    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    check(done != nullptr, "completion event");
    std::thread ui([&] {
        test_on_window_thread(desktop);
        SetEvent(done);
    });
    if (WaitForSingleObject(done, 8000) != WAIT_OBJECT_0) {
        std::cerr << "TIMEOUT waiting for window thread" << std::endl;
        std::_Exit(124);
    }
    ui.join();
    CloseHandle(done);
    check(CloseDesktop(desktop), "close test desktop");
    std::cout << "PASS pseudo minimize" << std::endl;
}
