#include "PseudoMinimizeHelper.h"

#include <chrono>
#include <mutex>
#include <unordered_map>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

struct PseudoMinimizeHelper::WindowState
{
    std::mutex mutex;
    std::atomic<PseudoMinimizeHelper*> owner { nullptr };
};

PseudoMinimizeHelper::PseudoMinimizeHelper(HWND hwnd)
    : hwnd_(hwnd)
{
    // 同一窗口的控制器共用一把锁。全局锁只用于查找，不跨 Win32 调用持有。
    static std::mutex mutex;
    static std::unordered_map<HWND, std::weak_ptr<WindowState>> windows;
    std::lock_guard lock(mutex);
    std::erase_if(windows, [](const auto& entry) { return entry.second.expired(); });
    auto& state = windows[hwnd];
    window_ = state.lock();
    if (!window_) {
        window_ = std::make_shared<WindowState>();
        state = window_;
    }
}

bool PseudoMinimizeHelper::is_pseudo_minimized() const
{
    return window_->owner == this;
}

PseudoMinimizeHelper::~PseudoMinimizeHelper()
{
    stop();
}

void PseudoMinimizeHelper::start()
{
    if (running_) {
        return;
    }

    running_ = true;
    monitor_thread_ = std::thread(&PseudoMinimizeHelper::monitor_thread_func, this);

    LogInfo << "PseudoMinimizeHelper started" << VAR_VOIDP(hwnd_);
}

void PseudoMinimizeHelper::stop()
{
    if (!running_) {
        return;
    }

    running_ = false;

    if (monitor_thread_.joinable()) {
        monitor_thread_.join();
    }

    // 确保退出时恢复窗口状态
    std::lock_guard lock(window_->mutex);
    if (is_pseudo_minimized()) {
        restore_window_attributes();
        window_->owner = nullptr;
        // 用户期望窗口处于最小化状态，所以恢复属性后再最小化
        if (!ShowWindow(hwnd_, SW_MINIMIZE)) {
            LogWarn << "ShowWindow(SW_MINIMIZE) failed on stop" << VAR_VOIDP(hwnd_);
        }
    }

    LogInfo << "PseudoMinimizeHelper stopped" << VAR_VOIDP(hwnd_);
}

void PseudoMinimizeHelper::ensure_not_minimized()
{
    if (!IsWindow(hwnd_)) {
        return;
    }

    if (IsIconic(hwnd_)) {
        apply_pseudo_minimize();
    }
}

void PseudoMinimizeHelper::monitor_thread_func()
{
    LogFunc;

    while (running_) {
        if (!IsWindow(hwnd_)) {
            LogWarn << "Window no longer valid, stopping monitor";
            std::lock_guard lock(window_->mutex);
            if (is_pseudo_minimized()) {
                window_->owner = nullptr;
            }
            break;
        }

        // ensure_not_minimized() 已在 screencap 前同步处理最小化→伪最小化，
        // 此处仅处理伪最小化→恢复（用户重新激活窗口时）
        if (is_pseudo_minimized() && GetForegroundWindow() == hwnd_) {
            revert_pseudo_minimize();
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void PseudoMinimizeHelper::apply_pseudo_minimize()
{
    std::lock_guard lock(window_->mutex);
    if (!running_ || !IsIconic(hwnd_)) {
        return;
    }

    // 再次最小化时沿用首次保存的属性，只有最初隐藏窗口的控制器负责恢复。
    if (window_->owner) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        return;
    }

    LogInfo << "Applying pseudo-minimize" << VAR_VOIDP(hwnd_);

    // 连接时窗口可能正由另一个控制器隐藏，直到实际修改窗口前才保存属性。
    SetLastError(0);
    original_ex_style_ = GetWindowLongPtr(hwnd_, GWL_EXSTYLE);
    if (original_ex_style_ == 0 && GetLastError() != 0) {
        LogError << "GetWindowLongPtr failed in apply" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
        return;
    }
    if ((original_ex_style_ & WS_EX_LAYERED)
        && !GetLayeredWindowAttributes(hwnd_, &original_color_key_, &original_alpha_, &original_flags_)) {
        LogWarn << "Cannot save layered window attributes, skipping pseudo-minimize" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
        return;
    }

    SetLastError(0);
    if (SetWindowLongPtr(hwnd_, GWL_EXSTYLE, original_ex_style_ | WS_EX_LAYERED | WS_EX_TRANSPARENT) == 0 && GetLastError() != 0) {
        LogError << "SetWindowLongPtr failed in apply" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
        return;
    }

    const DWORD flags = (original_ex_style_ & WS_EX_LAYERED) ? original_flags_ | LWA_ALPHA : LWA_ALPHA;
    if (!SetLayeredWindowAttributes(hwnd_, original_color_key_, 0, flags)) {
        LogError << "SetLayeredWindowAttributes failed in apply" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
        // 即使返回失败，系统也可能已经修改了透明度。
        restore_window_attributes();
        return;
    }

    // 以不激活方式还原窗口，使截图方式能工作
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);

    window_->owner = this;
}

void PseudoMinimizeHelper::revert_pseudo_minimize()
{
    std::lock_guard lock(window_->mutex);
    if (!is_pseudo_minimized()) {
        return;
    }

    LogInfo << "Reverting pseudo-minimize" << VAR_VOIDP(hwnd_);

    restore_window_attributes();
    window_->owner = nullptr;
}

void PseudoMinimizeHelper::restore_window_attributes()
{
    // 1. 直接恢复到保存的原始扩展样式，避免位操作导致的样式丢失
    SetLastError(0);
    if (SetWindowLongPtr(hwnd_, GWL_EXSTYLE, original_ex_style_) == 0 && GetLastError() != 0) {
        LogError << "SetWindowLongPtr failed in revert" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
    }

    // 2. 恢复透明度（需在恢复样式之后，因为原样式可能不含 WS_EX_LAYERED）
    if (original_ex_style_ & WS_EX_LAYERED) {
        if (!SetLayeredWindowAttributes(hwnd_, original_color_key_, original_alpha_, original_flags_)) {
            LogError << "SetLayeredWindowAttributes failed in revert" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
        }
    }
}

MAA_CTRL_UNIT_NS_END
