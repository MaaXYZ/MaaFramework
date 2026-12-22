#pragma once

#include <atomic>
#include <thread>

#include "MaaUtils/ScopeLeave.hpp"

#include "Base/WindowState.h"
#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class PseudoMinimizeHelper
{
public:
    using SetAttributes = decltype(&SetLayeredWindowAttributes);

    explicit PseudoMinimizeHelper(HWND hwnd, SetAttributes set_attributes = SetLayeredWindowAttributes);
    ~PseudoMinimizeHelper();

    PseudoMinimizeHelper(const PseudoMinimizeHelper&) = delete;
    PseudoMinimizeHelper& operator=(const PseudoMinimizeHelper&) = delete;

    void start();
    void stop();

    // 已隐藏的窗口也可能正在被另一控制器截图。只在本帧结束前阻止还原，
    // 避免连接时的试截图一直占用窗口，也不跨 PrintWindow 持锁。
    auto begin_capture()
    {
        ensure_not_minimized();
        return MAA_NS::ScopeLeaveHelper([this]() { end_capture(); });
    }

    bool is_pseudo_minimized() const;
    void revert_pseudo_minimize();

private:
    void monitor_thread_func();
    void ensure_not_minimized();
    void end_capture();
    void release(bool minimize);
    void restore_if_idle();

    HWND hwnd_ = nullptr;
    std::shared_ptr<WindowState> window_;
    SetAttributes set_attributes_;
    std::atomic<bool> running_ { false };
    std::thread monitor_thread_;
};

MAA_CTRL_UNIT_NS_END
