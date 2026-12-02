#include "Win32TargetSelector.h"

#include <chrono>
#include <thread>

#include "Common/Win32WindowFinder.hpp"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
using Clock = std::chrono::steady_clock;

std::optional<HWND> find_window(
    const boost::wregex& class_regex,
    const boost::wregex& window_regex,
    std::chrono::milliseconds timeout,
    const std::function<bool()>& cancelled)
{
    const auto deadline = Clock::now() + timeout;
    do {
        HWND match = nullptr;
        for (HWND hwnd : visible_top_level_windows()) {
            if ((cancelled && cancelled()) || (timeout.count() > 0 && Clock::now() >= deadline)) {
                return std::nullopt;
            }
            auto names = win32_window_names(hwnd);
            if (!names || !boost::regex_search(names->class_name, class_regex) || !boost::regex_search(names->window_name, window_regex)) {
                continue;
            }
            if (match) {
                LogError << "Window selector is ambiguous" << VAR_VOIDP(match) << VAR_VOIDP(hwnd);
                return std::nullopt;
            }
            match = hwnd;
        }
        if (match) {
            return match;
        }
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        std::this_thread::sleep_until(std::min(deadline, Clock::now() + std::chrono::milliseconds(50)));
    } while (Clock::now() < deadline);
    LogError << "Window selector timed out" << VAR(timeout);
    return std::nullopt;
}
}

std::optional<HWND> resolve_bind_target(const BindTargetParam& target, const std::function<bool()>& cancelled)
{
    if (!target.has_valid_selector()) {
        LogError << "Incomplete Win32 target selector";
        return std::nullopt;
    }
    if (target.method == BindTargetParam::Method::Desktop) {
        return HWND { };
    }

    const auto class_regex = regex_valid(to_u16(target.class_regex));
    const auto window_regex = regex_valid(to_u16(target.window_regex));
    if (!class_regex || !window_regex) {
        return std::nullopt;
    }
    try {
        return find_window(*class_regex, *window_regex, std::chrono::milliseconds(target.bind_timeout), cancelled);
    }
    catch (const std::runtime_error& error) {
        // Boost can reject a match at run time when it exceeds its complexity limit.
        LogError << "Window selector failed" << error.what();
        return std::nullopt;
    }
}

MAA_CTRL_UNIT_NS_END
