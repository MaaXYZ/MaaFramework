#include "WindowState.h"

#include <unordered_map>

#include "MaaUtils/Logger.h"
#include "MaaUtils/ScopeLeave.hpp"

MAA_CTRL_UNIT_NS_BEGIN

std::shared_ptr<WindowState> WindowState::acquire(HWND hwnd)
{
    static std::mutex mutex;
    static std::unordered_map<HWND, std::weak_ptr<WindowState>> windows;
    static std::atomic_ulong next_id = 0;

    for (;;) {
        std::shared_ptr<WindowState> previous;
        {
            std::lock_guard lock(mutex);
            std::erase_if(windows, [](const auto& entry) { return entry.second.expired(); });
            previous = windows[hwnd].lock();
        }
        if (previous && previous->current()) {
            return previous;
        }
        auto state = std::shared_ptr<WindowState>(new WindowState(hwnd, ++next_id));
        std::shared_ptr<WindowState> active;
        std::lock_guard lock(mutex);
        auto& entry = windows[hwnd];
        active = entry.lock();
        if (active == previous) {
            entry = state;
            return state;
        }
    }
}

WindowState::WindowState(HWND window, unsigned long id)
    : hwnd(window)
    , property_(L"MaaFramework.PseudoMinimize." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(id))
{
    // 窗口销毁后属性随之消失，即使同一线程复用 HWND 也不会继承旧快照。
    if (!SetPropW(hwnd, property_.c_str(), ULongToHandle(1))) {
        LogWarn << "Cannot identify target window" << VAR_VOIDP(hwnd) << VAR(GetLastError());
    }
}

WindowState::~WindowState()
{
    if (current()) {
        RemovePropW(hwnd, property_.c_str());
    }
}

bool WindowState::current() const
{
    return GetPropW(hwnd, property_.c_str()) != nullptr;
}

bool WindowState::try_change(const std::function<bool()>& change)
{
    {
        std::lock_guard lock(mutex_);
        if (changing_ != std::thread::id {}) {
            return false;
        }
        changing_ = std::this_thread::get_id();
    }
    OnScopeLeave([this] { finish_change(); });
    return current() && change();
}

void WindowState::cleanup(std::function<void()> change)
{
    {
        std::lock_guard lock(mutex_);
        if (changing_ != std::thread::id {}) {
            pending_.push_back(std::move(change));
            return;
        }
        changing_ = std::this_thread::get_id();
    }
    OnScopeLeave([this] { finish_change(); });
    if (current()) {
        change();
    }
}

void WindowState::finish_change()
{
    for (;;) {
        std::function<void()> action;
        {
            std::lock_guard lock(mutex_);
            if (pending_.empty()) {
                changing_ = {};
                return;
            }
            action = std::move(pending_.front());
            pending_.pop_front();
        }
        if (current()) {
            action();
        }
    }
}

void WindowState::join(std::thread& worker, const std::atomic_bool& finished)
{
    if (!worker.joinable()) {
        return;
    }
    // 本控制器的后台线程可能正在替别的控制器归还窗口。只在它确实持有操作权时
    // 处理发给本窗口线程的同步消息，不取走应用排队的输入或退出消息。
    if (GetWindowThreadProcessId(hwnd, nullptr) == GetCurrentThreadId()) {
        while (!finished) {
            bool changing;
            {
                std::lock_guard lock(mutex_);
                changing = changing_ == worker.get_id();
            }
            if (changing) {
                MSG message {};
                PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
            }
            Sleep(1);
        }
    }
    worker.join();
}

bool WindowState::prepare_touch_layer(LONG_PTR style, bool& retained)
{
    if (!current()) {
        return false;
    }
    if (style & WS_EX_LAYERED) {
        // 只对本进程添加的临时样式计数。目标窗口原有的分层属性不能被销毁。
        if (!retained && touch_layer_) {
            retained = true;
            ++touch_layer_->users;
        }
        return true;
    }

    SetLastError(0);
    if (!SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED) && GetLastError()) {
        LogError << "Cannot add the touch layer" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        return false;
    }
    if (!current()) {
        return false;
    }

    // 不能沿用上次借用的透明度（伪最小化时可能为零）。
    const bool initialized = SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA) != FALSE;
    if (!initialized) {
        LogError << "Cannot initialize the touch layer" << VAR_VOIDP(hwnd) << VAR(GetLastError());
        if (!current()) {
            return false;
        }
        SetLastError(0);
        if (SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style) || !GetLastError()) {
            return false;
        }
        // 回滚失败也必须登记这份样式，留给归还时处理。
    }
    if (!touch_layer_) {
        touch_layer_.emplace();
    }
    touch_layer_->originally_transparent = (style & WS_EX_TRANSPARENT) != 0;
    if (!retained) {
        retained = true;
        ++touch_layer_->users;
    }
    return initialized;
}

bool WindowState::release_touch_layer()
{
    if (!touch_layer_) {
        return true;
    }
    if (touch_layer_->users > 1) {
        --touch_layer_->users;
        return true;
    }

    // 只有新增的穿透位或改变的分层属性才说明样式已被第三方接管。
    const auto still_ours = [this](const WindowAttributes& attributes) {
        return attributes.alpha == 255 && attributes.flags == LWA_ALPHA
               && (!(attributes.style & WS_EX_TRANSPARENT) || touch_layer_->originally_transparent);
    };
    if (original) {
        // 抬手后仍保留临时分层位，截图可能已经把它保存到快照。
        // 此时只能修改归还目标，直接摘掉样式会暴露正在截图的窗口。
        if (still_ours(*original)) {
            original->style &= ~static_cast<LONG_PTR>(WS_EX_LAYERED);
        }
        touch_layer_.reset();
        return true;
    }

    WindowAttributes actual;
    SetLastError(0);
    actual.style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!actual.style && GetLastError()) {
        return false;
    }
    if (actual.style & WS_EX_LAYERED) {
        if (!GetLayeredWindowAttributes(hwnd, nullptr, &actual.alpha, &actual.flags) || !current()) {
            return false;
        }
        if (still_ours(actual)) {
            SetLastError(0);
            if (!SetWindowLongPtrW(hwnd, GWL_EXSTYLE, actual.style & ~static_cast<LONG_PTR>(WS_EX_LAYERED)) && GetLastError()) {
                return false;
            }
        }
    }
    touch_layer_.reset();
    return true;
}

bool WindowState::release_touch(BYTE dim_alpha, COLORREF key, BYTE alpha, DWORD flags, bool transparent)
{
    if (!original || !(original->style & WS_EX_LAYERED) || original->alpha != dim_alpha || original->key != key
        || original->flags != (LWA_ALPHA | (flags & LWA_COLORKEY))) {
        return false;
    }
    original->key = key;
    original->alpha = alpha;
    original->flags = flags;
    if (transparent) {
        original->style |= WS_EX_TRANSPARENT;
    }
    return true;
}

MAA_CTRL_UNIT_NS_END
