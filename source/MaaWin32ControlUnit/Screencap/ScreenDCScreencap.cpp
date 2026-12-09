#include "ScreenDCScreencap.h"

#include "Base/ForegroundUtils.h"
#include "HwndUtils.hpp"
#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
bool locate_client_area(HWND hwnd, RECT& rect, POINT& origin)
{
    if (!ensure_foreground_with_cooldown(hwnd)) {
        LogWarn << "Failed to ensure foreground window before screencap";
    }
    if (!ensure_window_on_screen(hwnd)) {
        LogWarn << "Failed to ensure window on screen";
    }
    if (!GetClientRect(hwnd, &rect) || !ClientToScreen(hwnd, &origin)) {
        LogError << "Failed to locate client area" << GetLastError();
        return false;
    }
    return true;
}
} // namespace

std::optional<cv::Mat> ScreenDCScreencap::screencap()
{
    POINT origin { };
    RECT rect { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    if (hwnd_ && !locate_client_area(hwnd_, rect, origin)) {
        return std::nullopt;
    }

    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) {
        LogError << "Invalid window size" << VAR(width) << VAR(height);
        return std::nullopt;
    }

    HDC screen_dc = nullptr;
    HDC mem_dc = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ old_obj = nullptr;

    OnScopeLeave([&]() {
        if (old_obj) {
            SelectObject(mem_dc, old_obj);
        }
        if (bitmap) {
            DeleteObject(bitmap);
        }
        if (mem_dc) {
            DeleteDC(mem_dc);
        }
        if (screen_dc) {
            ReleaseDC(nullptr, screen_dc);
        }
    });

    // 获取屏幕DC
    screen_dc = GetDC(nullptr);
    if (!screen_dc) {
        LogError << "GetDC failed, error code: " << GetLastError();
        return std::nullopt;
    }

    mem_dc = CreateCompatibleDC(screen_dc);
    if (!mem_dc) {
        LogError << "CreateCompatibleDC failed, error code: " << GetLastError();
        return std::nullopt;
    }

    // RDP may use a different native color depth. Request top-down BGRA pixels explicitly.
    BITMAPINFO info { };
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    bitmap = CreateDIBSection(screen_dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    if (!bitmap || !pixels) {
        LogError << "CreateDIBSection failed" << GetLastError();
        return std::nullopt;
    }

    old_obj = SelectObject(mem_dc, bitmap);
    if (!old_obj) {
        LogError << "SelectObject failed" << GetLastError();
        return std::nullopt;
    }

    if (!BitBlt(mem_dc, 0, 0, width, height, screen_dc, origin.x, origin.y, SRCCOPY) || !GdiFlush()) {
        LogError << "Screen copy failed" << GetLastError();
        return std::nullopt;
    }
    return bgra_to_bgr(cv::Mat(height, width, CV_8UC4, pixels));
}

MAA_CTRL_UNIT_NS_END
