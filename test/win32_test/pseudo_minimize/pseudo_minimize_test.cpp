#include "Screencap/PseudoMinimizeHelper.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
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

void touch_handoff(HWND hwnd)
{
    using MaaNS::CtrlUnitNs::WindowAttributes;

    auto state = WindowState::acquire(hwnd);
    state->original = WindowAttributes { WS_EX_LAYERED, 0, 1, LWA_ALPHA };
    check(state->release_touch(1, 0, 255, LWA_ALPHA, false, true), "hand off temporary touch layer");
    check(!(state->original->style & WS_EX_LAYERED), "touch-added layer not retained");

    const COLORREF key = RGB(10, 20, 30);
    constexpr DWORD flags = LWA_ALPHA | LWA_COLORKEY;
    state->original = WindowAttributes { WS_EX_LAYERED, key, 1, flags };
    check(!state->release_touch(1, 0, 123, flags, true, false), "unrelated color key rejected");
    check(state->release_touch(1, key, 123, flags, true, false), "hand off original touch attributes");
    check(state->original->alpha == 123 && (state->original->style & WS_EX_TRANSPARENT), "original opacity and click-through restored");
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

int main()
{
    WNDCLASSW wc {};
    wc.lpfnWndProc = DefWindowProcW;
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
            touch_handoff(hwnd);
            two_controllers(hwnd);
            replaced_window(hwnd);
        }
        else {
            layered_window(hwnd, static_cast<BYTE>(alpha), force_failure);
        }
        check(DestroyWindow(hwnd), "destroy owned fixture");
    }
    check(UnregisterClassW(wc.lpszClassName, wc.hInstance), "unregister fixture class");
}
