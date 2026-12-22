#include "WindowState.h"

#include <unordered_map>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

std::shared_ptr<WindowState> WindowState::acquire(HWND hwnd)
{
    static std::mutex mutex;
    static std::unordered_map<HWND, std::weak_ptr<WindowState>> windows;
    static unsigned long next_id = 0;
    std::lock_guard lock(mutex);
    std::erase_if(windows, [](const auto& entry) { return entry.second.expired(); });
    auto& entry = windows[hwnd];
    if (auto state = entry.lock(); state && state->current()) {
        return state;
    }
    auto state = std::shared_ptr<WindowState>(new WindowState(hwnd, ++next_id));
    entry = state;
    return state;
}

WindowState::WindowState(HWND hwnd, unsigned long id)
    : hwnd_(hwnd)
    , property_(L"MaaFramework.PseudoMinimize." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(id))
{
    // 窗口销毁后属性随之消失，即使同一线程复用 HWND 也不会继承旧快照。
    if (!SetPropW(hwnd_, property_.c_str(), ULongToHandle(1))) {
        LogWarn << "Cannot identify target window" << VAR_VOIDP(hwnd_) << VAR(GetLastError());
    }
}

WindowState::~WindowState()
{
    if (current()) {
        RemovePropW(hwnd_, property_.c_str());
    }
}

bool WindowState::current() const
{
    return GetPropW(hwnd_, property_.c_str()) != nullptr;
}

bool WindowState::release_touch(BYTE dim_alpha, COLORREF key, BYTE alpha, DWORD flags, bool transparent, bool added_layer)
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
    if (added_layer) {
        original->style &= ~static_cast<LONG_PTR>(WS_EX_LAYERED);
    }
    return true;
}

MAA_CTRL_UNIT_NS_END
