#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>

#include "MaaUtils/SafeWindows.hpp"

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

struct WindowAttributes
{
    LONG_PTR style = 0;
    COLORREF key = 0;
    BYTE alpha = 255;
    DWORD flags = 0;
    decltype(&SetLayeredWindowAttributes) set_attributes = SetLayeredWindowAttributes;
};

struct CaptureOwner
{
    std::atomic_bool hidden = false;
    std::atomic_uint64_t generation = 0;
};

// 不同控制器可能绑定同一 HWND。窗口 API 可以同步回调窗口线程，因此只在锁内登记
// 当前操作和后续归还请求。新操作不能等待，归还请求则由当前操作按序处理。
struct WindowState
{
    static std::shared_ptr<WindowState> acquire(HWND hwnd);
    ~WindowState();

    bool current() const;
    bool try_change(const std::function<bool()>& change);
    void cleanup(std::function<void()> change);
    void join(std::thread& worker, const std::atomic_bool& finished);

    // 以下状态仅在 try_change 或 cleanup 的回调内访问。
    bool prepare_touch_layer(LONG_PTR style, bool& retained);
    bool release_touch_layer();
    bool release_touch(BYTE dim_alpha, COLORREF key, BYTE alpha, DWORD flags, bool transparent);

    std::optional<WindowAttributes> original;
    std::unordered_set<std::shared_ptr<CaptureOwner>> users;
    size_t captures = 0;
    bool minimize_on_release = false;
    const HWND hwnd;

private:
    WindowState(HWND hwnd, unsigned long id);
    void finish_change();

    std::wstring property_;
    std::mutex mutex_;
    std::thread::id changing_;
    std::deque<std::function<void()>> pending_;

    // 只记录触控临时添加的分层位。原生分层窗口始终没有这笔清理责任。
    struct TouchLayer
    {
        size_t users = 0;
        bool originally_transparent = false;
    };

    std::optional<TouchLayer> touch_layer_;
};

MAA_CTRL_UNIT_NS_END
