#include "PseudoMinimizeHelper.h"

#include <chrono>

#include "MaaUtils/Logger.h"
#include "MaaUtils/ScopeLeave.hpp"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
constexpr LONG_PTR kCaptureStyles = WS_EX_LAYERED | WS_EX_TRANSPARENT;

bool read_style(HWND hwnd, LONG_PTR& style)
{
    SetLastError(0);
    style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    return style != 0 || GetLastError() == 0;
}

bool write_style(HWND hwnd, LONG_PTR style)
{
    SetLastError(0);
    return SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style) != 0 || GetLastError() == 0;
}

bool matches_layer(HWND hwnd, const WindowAttributes& saved)
{
    COLORREF key = 0;
    BYTE alpha = 0;
    DWORD flags = 0;
    return GetLayeredWindowAttributes(hwnd, &key, &alpha, &flags) && flags == saved.flags && (!(flags & LWA_ALPHA) || alpha == saved.alpha)
           && (!(flags & LWA_COLORKEY) || key == saved.key);
}

void restore_if_idle(WindowState& window)
{
    if (!window.original || !window.users.empty() || window.captures || !window.current()) {
        return;
    }

    // 停用时先最小化仍然透明的窗口，避免在恢复样式和最小化之间露出一帧。
    HWND hwnd = window.hwnd;
    if (window.minimize_on_release && !IsIconic(hwnd)) {
        ShowWindow(hwnd, SW_SHOWMINNOACTIVE);
        if (!window.current() || !IsIconic(hwnd)) {
            return;
        }
    }

    const auto& saved = *window.original;
    LONG_PTR style = 0;
    if (!read_style(hwnd, style) || !window.current() || !write_style(hwnd, (style & ~kCaptureStyles) | (saved.style & kCaptureStyles))) {
        LogError << "Cannot restore window styles" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        return;
    }
    if (window.current() && (saved.style & WS_EX_LAYERED) && !saved.set_attributes(hwnd, saved.key, saved.alpha, saved.flags)
        && !matches_layer(hwnd, saved)) {
        LogError << "Cannot restore layered window attributes" << VAR_VOIDP(hwnd);
        return;
    }
    window.original.reset();
    window.minimize_on_release = false;
}

bool hide(WindowState& window, PseudoMinimizeHelper::SetAttributes set_attributes)
{
    if (window.original) {
        // 重复最小化时，窗口可能已被目标程序重新设置。不能只凭上次快照就将其显示。
        LONG_PTR style = 0;
        BYTE alpha = 255;
        DWORD flags = 0;
        return !window.users.empty() && read_style(window.hwnd, style) && (style & kCaptureStyles) == kCaptureStyles
               && GetLayeredWindowAttributes(window.hwnd, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha == 0;
    }

    HWND hwnd = window.hwnd;
    WindowAttributes saved;
    saved.set_attributes = set_attributes;
    if (!read_style(hwnd, saved.style)) {
        LogError << "Cannot read window style" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        return false;
    }
    if ((saved.style & WS_EX_LAYERED) && !GetLayeredWindowAttributes(hwnd, &saved.key, &saved.alpha, &saved.flags)) {
        LogWarn << "Cannot save layered window attributes" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        return false;
    }
    if (!window.current() || !write_style(hwnd, saved.style | kCaptureStyles)) {
        LogError << "Cannot set capture styles" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        return false;
    }

    // 即使属性写入失败，系统也可能已经改变透明度。保留快照以便回滚。
    window.original = saved;
    if (!window.current() || !set_attributes(hwnd, saved.key, 0, saved.flags | LWA_ALPHA)) {
        LogWarn << "Cannot hide window" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        return false;
    }
    return true;
}

bool prepare_capture(
    WindowState& window,
    const std::shared_ptr<CaptureOwner>& owner,
    uint64_t generation,
    PseudoMinimizeHelper::SetAttributes set_attributes)
{
    restore_if_idle(window);
    if (!window.current() || owner->generation != generation) {
        return false;
    }
    if (IsIconic(window.hwnd)) {
        if (!hide(window, set_attributes) || !window.current() || owner->generation != generation) {
            restore_if_idle(window);
            return false;
        }
        window.users.insert(owner);
        owner->hidden = true;
        ShowWindow(window.hwnd, SW_SHOWNOACTIVATE);
        if (!window.current() || owner->generation != generation) {
            return false;
        }
    }
    ++window.captures;
    return true;
}

}

PseudoMinimizeHelper::PseudoMinimizeHelper(HWND hwnd, SetAttributes set_attributes)
    : window_(WindowState::acquire(hwnd))
    , set_attributes_(set_attributes)
{
}

PseudoMinimizeHelper::~PseudoMinimizeHelper()
{
    stop();
}

void PseudoMinimizeHelper::start()
{
    std::lock_guard lock(monitor_mutex_);
    if (running_ || stopping_) {
        return;
    }
    running_ = true;
    monitor_done_ = false;
    monitor_thread_ = std::thread(&PseudoMinimizeHelper::monitor_thread_func, this);
}

void PseudoMinimizeHelper::stop()
{
    {
        std::lock_guard lock(monitor_mutex_);
        if (!running_.exchange(false)) {
            return;
        }
        stopping_ = true;
    }
    wakeup_.notify_one();
    release(true);
    window_->join(monitor_thread_, monitor_done_);
    std::lock_guard lock(monitor_mutex_);
    stopping_ = false;
}

bool PseudoMinimizeHelper::is_pseudo_minimized() const
{
    return running_ && owner_->hidden && window_->current();
}

void PseudoMinimizeHelper::monitor_thread_func()
{
    OnScopeLeave([this] { monitor_done_ = true; });

    std::unique_lock lock(monitor_mutex_);
    while (!wakeup_.wait_for(lock, std::chrono::milliseconds(100), [this] { return !running_; })) {
        lock.unlock();
        window_->try_change([this] {
            if (!running_) {
                return false;
            }
            if (window_->original && GetForegroundWindow() == window_->hwnd) {
                for (const auto& owner : window_->users) {
                    owner->hidden = false;
                }
                window_->users.clear();
                window_->minimize_on_release = false;
            }
            restore_if_idle(*window_);
            return true;
        });
        lock.lock();
    }
}

PseudoMinimizeHelper::Capture PseudoMinimizeHelper::begin_capture()
{
    auto window = window_;
    auto owner = owner_;
    const auto generation = owner->generation.load();
    const auto set_attributes = set_attributes_;

    const bool ready = running_ && window->try_change([&] { return prepare_capture(*window, owner, generation, set_attributes); });
    return Capture(ready ? std::move(window) : nullptr);
}

PseudoMinimizeHelper::Capture::~Capture()
{
    if (!window_) {
        return;
    }
    window_->cleanup([window = window_] {
        --window->captures;
        restore_if_idle(*window);
    });
}

void PseudoMinimizeHelper::revert_pseudo_minimize()
{
    release(false);
}

void PseudoMinimizeHelper::release(bool minimize)
{
    ++owner_->generation;
    window_->cleanup([window = window_, owner = owner_, minimize] {
        if (window->users.erase(owner) && window->users.empty()) {
            window->minimize_on_release = minimize;
        }
        owner->hidden = false;
        restore_if_idle(*window);
    });
}

MAA_CTRL_UNIT_NS_END
