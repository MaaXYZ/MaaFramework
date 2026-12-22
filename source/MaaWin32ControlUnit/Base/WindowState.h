#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_set>

#include "MaaUtils/SafeWindows.hpp"

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class PseudoMinimizeHelper;

struct WindowAttributes
{
    LONG_PTR style = 0;
    COLORREF key = 0;
    BYTE alpha = 255;
    DWORD flags = 0;
};

// 输入和截图可能属于不同控制器，但改变的是同一个窗口。
struct WindowState
{
    static std::shared_ptr<WindowState> acquire(HWND hwnd);
    ~WindowState();

    bool current() const;

    // 触控归还时窗口可能已被截图接管。归还到快照，避免提前显示窗口。
    bool release_touch(BYTE dim_alpha, COLORREF key, BYTE alpha, DWORD flags, bool transparent, bool added_layer);

    std::mutex mutex;
    std::optional<WindowAttributes> original;
    std::unordered_set<const PseudoMinimizeHelper*> users;
    size_t captures = 0;
    bool minimize_on_release = false;

private:
    WindowState(HWND hwnd, unsigned long id);
    HWND hwnd_;
    std::wstring property_;
};

MAA_CTRL_UNIT_NS_END
