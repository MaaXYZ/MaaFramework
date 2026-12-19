#include "PseudoMinimizeHelper.h"

#include <chrono>

#include "MaaUtils/Logger.h"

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
}

PseudoMinimizeHelper::PseudoMinimizeHelper(HWND hwnd, SetAttributes set_attributes)
    : hwnd_(hwnd)
    , window_(WindowState::acquire(hwnd))
    , set_attributes_(set_attributes)
{
}

PseudoMinimizeHelper::~PseudoMinimizeHelper()
{
    stop();
}

void PseudoMinimizeHelper::start()
{
    if (!running_.exchange(true)) {
        monitor_thread_ = std::thread(&PseudoMinimizeHelper::monitor_thread_func, this);
    }
}

void PseudoMinimizeHelper::stop()
{
    if (!running_.exchange(false)) {
        return;
    }
    if (monitor_thread_.joinable()) {
        monitor_thread_.join();
    }
    release(true);
}

bool PseudoMinimizeHelper::is_pseudo_minimized() const
{
    std::lock_guard lock(window_->mutex);
    return window_->users.contains(this);
}

void PseudoMinimizeHelper::monitor_thread_func()
{
    while (running_) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        // 停止时窗口线程可能在等待本线程退出，不能阻塞在跨线程窗口调用持有的锁上。
        std::unique_lock lock(window_->mutex, std::try_to_lock);
        if (!lock) {
            continue;
        }
        if (!running_ || !window_->current()) {
            break;
        }
        if (window_->original && GetForegroundWindow() == hwnd_) {
            window_->users.clear();
            window_->minimize_on_release = false;
        }
        // 上次恢复若失败，保留原快照，下一轮重试。
        restore_if_idle();
    }
}

void PseudoMinimizeHelper::ensure_not_minimized()
{
    std::lock_guard lock(window_->mutex);
    restore_if_idle();
    ++window_->captures;
    if (!running_ || !IsIconic(hwnd_) || !window_->current()) {
        return;
    }

    // 跨控制器重复最小化时不能把已隐藏的样式当成原始状态。
    if (window_->original && window_->users.empty()) {
        // 前一帧尚未完成回滚，不能将状态不明的窗口直接显示。
        return;
    }
    if (!window_->original) {
        WindowAttributes saved;
        if (!read_style(hwnd_, saved.style)) {
            LogError << "Cannot read window style" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
            return;
        }
        if ((saved.style & WS_EX_LAYERED) && !GetLayeredWindowAttributes(hwnd_, &saved.key, &saved.alpha, &saved.flags)) {
            LogWarn << "Cannot save layered window attributes" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
            return;
        }
        if (!write_style(hwnd_, saved.style | kCaptureStyles)) {
            LogError << "Cannot set capture styles" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
            return;
        }
        window_->original = saved;
        if (!set_attributes_(hwnd_, saved.key, 0, saved.flags | LWA_ALPHA)) {
            // 即使调用失败，系统也可能已改变透明度。帧结束时回滚。
            LogWarn << "Cannot hide window" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
            return;
        }
    }
    window_->users.insert(this);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

void PseudoMinimizeHelper::end_capture()
{
    std::lock_guard lock(window_->mutex);
    --window_->captures;
    restore_if_idle();
}

void PseudoMinimizeHelper::revert_pseudo_minimize()
{
    release(false);
}

void PseudoMinimizeHelper::release(bool minimize)
{
    std::lock_guard lock(window_->mutex);
    if (window_->users.erase(this) && window_->users.empty()) {
        window_->minimize_on_release = minimize;
    }
    restore_if_idle();
}

void PseudoMinimizeHelper::restore_if_idle()
{
    if (!window_->original || !window_->users.empty() || window_->captures || !window_->current()) {
        return;
    }

    // 仅归还截图借用的两位。触控可能已撤销 WS_EX_NOACTIVATE 等临时样式。
    const auto& saved = *window_->original;
    LONG_PTR style = 0;
    if (!read_style(hwnd_, style) || !write_style(hwnd_, (style & ~kCaptureStyles) | (saved.style & kCaptureStyles))) {
        LogError << "Cannot restore window styles" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
        return;
    }
    if ((saved.style & WS_EX_LAYERED) && !set_attributes_(hwnd_, saved.key, saved.alpha, saved.flags) && !matches_layer(hwnd_, saved)) {
        LogError << "Cannot restore layered window attributes" << VAR_VOIDP(hwnd_);
        return;
    }
    window_->original.reset();
    if (window_->minimize_on_release) {
        window_->minimize_on_release = false;
        ShowWindow(hwnd_, SW_MINIMIZE);
    }
}

MAA_CTRL_UNIT_NS_END
