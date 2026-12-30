#pragma once

#include <atomic>
#include <condition_variable>
#include <thread>
#include <utility>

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

    // 帧只保护快照的生命周期。调用 PrintWindow 时不占用窗口操作权。
    class Capture
    {
    public:
        ~Capture();

        Capture(const Capture&) = delete;
        Capture& operator=(const Capture&) = delete;

        explicit operator bool() const { return window_ != nullptr; }

    private:
        friend class PseudoMinimizeHelper;

        explicit Capture(std::shared_ptr<WindowState> window)
            : window_(std::move(window))
        {
        }

        std::shared_ptr<WindowState> window_;
    };

    Capture begin_capture();

    bool is_pseudo_minimized() const;
    void revert_pseudo_minimize();

private:
    void monitor_thread_func();
    void release(bool minimize);

    std::shared_ptr<WindowState> window_;
    std::shared_ptr<CaptureOwner> owner_ = std::make_shared<CaptureOwner>();
    SetAttributes set_attributes_;
    std::atomic<bool> running_ { false };
    std::atomic_bool monitor_done_ = true;
    std::thread monitor_thread_;
    std::mutex monitor_mutex_;
    std::condition_variable wakeup_;
    bool stopping_ = false;
};

MAA_CTRL_UNIT_NS_END
