#include "Screencap/PseudoMinimizeHelper.h"

#include <cstdlib>
#include <iostream>

namespace
{
using MaaNS::CtrlUnitNs::PseudoMinimizeHelper;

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
    helper.ensure_not_minimized();
    check(!IsIconic(hwnd), "capture window restored");
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    check((style & WS_EX_LAYERED) != 0, "layered window");
    BYTE alpha = 255;
    DWORD flags = 0;
    check(GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0, "invisible during capture");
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

    minimize(hwnd, first);
    minimize(hwnd, first);
    minimize(hwnd, second);
    check(first.is_pseudo_minimized() && !second.is_pseudo_minimized(), "repeated minimize keeps the original owner");
    first.stop();
    check(IsIconic(hwnd) && GetWindowLongPtrW(hwnd, GWL_EXSTYLE) == style, "stop restored original style and minimized");
}

void layered_window(HWND hwnd, BYTE alpha)
{
    const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    check((style & WS_EX_TRANSPARENT) && (style & WS_EX_LAYERED), "original layered window is click-through");
    constexpr COLORREF key = RGB(10, 20, 30);
    constexpr DWORD flags = LWA_COLORKEY | LWA_ALPHA;
    PseudoMinimizeHelper helper(hwnd);
    helper.start();
    ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
    check(IsIconic(hwnd), "layered fixture minimized");
    check(SetLayeredWindowAttributes(hwnd, key, alpha, flags), "set original layered attributes");

    // Non-interactive desktops can report a redraw failure after changing the attributes.
    const bool can_redraw = SetLayeredWindowAttributes(hwnd, key, alpha, flags) != FALSE;
    check(can_redraw || GetLastError() == ERROR_GEN_FAILURE, "probe layered redraw");
    helper.ensure_not_minimized();
    if (can_redraw) {
        check(helper.is_pseudo_minimized() && !IsIconic(hwnd), "layered window restored for capture");
        helper.revert_pseudo_minimize();
    }
    else {
        check(!helper.is_pseudo_minimized() && IsIconic(hwnd), "failed layered update rolled back");
        std::cout << "Layered redraw unavailable, checking rollback\n";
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
    for (int alpha : { -1, 123, 0 }) {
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
            two_controllers(hwnd);
        }
        else {
            layered_window(hwnd, static_cast<BYTE>(alpha));
        }
        check(DestroyWindow(hwnd), "destroy owned fixture");
    }
    check(UnregisterClassW(wc.lpszClassName, wc.hInstance), "unregister fixture class");
}
