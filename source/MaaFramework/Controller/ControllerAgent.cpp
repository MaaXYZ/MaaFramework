#include "ControllerAgent.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <optional>

#include "Global/OptionMgr.h"
#include "Global/PluginMgr.h"
#include "MaaFramework/MaaMsg.h"
#include "MaaUtils/ImageIo.h"
#include "MaaUtils/NoWarningCV.hpp"
#include "Resource/ResourceMgr.h"

MAA_CTRL_NS_BEGIN

namespace
{
constexpr auto kSwipeInterval = std::chrono::milliseconds(10);

cv::Point
    interpolate_swipe_point(cv::Point begin, cv::Point end, std::chrono::steady_clock::duration elapsed, std::chrono::milliseconds duration)
{
    const double progress = std::chrono::duration<double, std::milli>(elapsed).count() / duration.count();
    return { static_cast<int>(std::lerp(begin.x, end.x, progress)), static_cast<int>(std::lerp(begin.y, end.y, progress)) };
}
} // namespace

ControllerAgent::ControllerAgent(std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> control_unit)
    : control_unit_(std::move(control_unit))
    , bindable_unit_(std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::BindableUnit>(control_unit_))
{
    LogFunc << VAR(control_unit_);

    auto& plugin_mgr = MAA_GLOBAL_NS::PluginMgr::get_instance();
    plugin_mgr.instance_created();
    LogInfo << VAR(plugin_mgr.get_names());

    for (const auto& sink : plugin_mgr.get_ctrl_sinks()) {
        notifier_.add_plugin_sink(sink, this);
    }

    action_runner_ =
        std::make_unique<AsyncRunner<Action>>(std::bind(&ControllerAgent::run_action, this, std::placeholders::_1, std::placeholders::_2));
    notifier_.notify_plugins(this, MaaMsg_Controller_Created, json::object { });
}

ControllerAgent::~ControllerAgent()
{
    LogFunc;

    need_to_stop_ = true;
    action_runner_->release();

    auto_release_pressed();
    notifier_.notify_plugins(this, MaaMsg_Controller_Destroying, json::object { });
    MAA_GLOBAL_NS::PluginMgr::get_instance().instance_destroyed();
}

bool ControllerAgent::set_option(MaaCtrlOption key, MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogInfo << VAR(key) << VAR(value) << VAR(val_size);

    switch (key) {
    case MaaCtrlOption_ScreenshotTargetLongSide:
        return set_image_target_long_side(value, val_size);
    case MaaCtrlOption_ScreenshotTargetShortSide:
        return set_image_target_short_side(value, val_size);
    case MaaCtrlOption_ScreenshotTargetExpand:
        return set_image_target_expand(value, val_size);
    case MaaCtrlOption_ScreenshotUseRawSize:
        return set_image_use_raw_size(value, val_size);
    case MaaCtrlOption_MouseLockFollow:
        return set_mouse_lock_follow_option(value, val_size);
    case MaaCtrlOption_ScreenshotResizeMethod:
        return set_screenshot_resize_method(value, val_size);
    case MaaCtrlOption_BackgroundManagedKeys:
        return set_background_managed_keys_option(value, val_size);

    default:
        LogError << "Unknown key" << VAR(key) << VAR(value);
        return false;
    }
}

MaaCtrlId ControllerAgent::post_connection()
{
    return post_notified({ .type = Action::Type::connect });
}

MaaCtrlId ControllerAgent::post_click(int x, int y, int contact, int pressure)
{
    ClickParam p { .point = { x, y }, .contact = contact, .pressure = pressure };
    return post_notified({ .type = Action::Type::click, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_swipe(int x1, int y1, int x2, int y2, int duration, int contact, int pressure)
{
    SwipeParam p { .begin = { x1, y1 },
                   .end = { { x2, y2 } },
                   .duration = { static_cast<uint>(duration) },
                   .contact = contact,
                   .pressure = pressure };
    return post_notified({ .type = Action::Type::swipe, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_click_key(int keycode)
{
    ClickKeyParam p { .keycode = { keycode } };
    return post_notified({ .type = Action::Type::click_key, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_input_text(const std::string& text)
{
    InputTextParam p { .text = text };
    return post_notified({ .type = Action::Type::input_text, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_start_app(const std::string& intent)
{
    AppParam p { .package = intent };
    return post_notified({ .type = Action::Type::start_app, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_stop_app(const std::string& intent)
{
    AppParam p { .package = intent };
    return post_notified({ .type = Action::Type::stop_app, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_screencap()
{
    return post_notified({ .type = Action::Type::screencap });
}

MaaCtrlId ControllerAgent::post_touch_down(int contact, int x, int y, int pressure)
{
    TouchParam p { .contact = contact, .point = { x, y }, .pressure = pressure };
    return post_notified({ .type = Action::Type::touch_down, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_touch_move(int contact, int x, int y, int pressure)
{
    TouchParam p { .contact = contact, .point = { x, y }, .pressure = pressure };
    return post_notified({ .type = Action::Type::touch_move, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_touch_up(int contact)
{
    TouchParam p { .contact = contact };
    return post_notified({ .type = Action::Type::touch_up, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_relative_move(int dx, int dy)
{
    RelativeMoveParam p { .dx = dx, .dy = dy };
    return post_notified({ .type = Action::Type::relative_move, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_key_down(int keycode)
{
    ClickKeyParam p { .keycode = { keycode } };
    return post_notified({ .type = Action::Type::key_down, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_key_up(int keycode)
{
    ClickKeyParam p { .keycode = { keycode } };
    return post_notified({ .type = Action::Type::key_up, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_scroll(int dx, int dy)
{
    ScrollParam p { .dx = dx, .dy = dy };
    return post_notified({ .type = Action::Type::scroll, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_shell(const std::string& cmd, int64_t timeout)
{
    ShellParam p { .cmd = cmd, .shell_timeout = timeout };
    return post_notified({ .type = Action::Type::shell, .param = std::move(p) });
}

MaaCtrlId ControllerAgent::post_inactive()
{
    return post_notified({ .type = Action::Type::inactive });
}

MaaStatus ControllerAgent::status(MaaCtrlId ctrl_id) const
{
    if (!action_runner_) {
        LogError << "action_runner_ is nullptr";
        return MaaStatus_Invalid;
    }
    return static_cast<MaaStatus>(action_runner_->status(ctrl_id));
}

MaaStatus ControllerAgent::wait(MaaCtrlId ctrl_id) const
{
    if (!action_runner_) {
        LogError << "action_runner_ is nullptr";
        return MaaStatus_Invalid;
    }
    if (ctrl_id == MaaInvalidId) {
        return MaaStatus_Invalid;
    }

    action_runner_->wait(ctrl_id);
    return status(ctrl_id);
}

bool ControllerAgent::connected() const
{
    if (!control_unit_) {
        return false;
    }
    return control_unit_->connected();
}

cv::Mat ControllerAgent::cached_image() const
{
    if (bindable_unit_ && !bindable_unit_->target_available()) {
        return { };
    }
    std::unique_lock lock(image_mutex_);
    return switching_target_ ? cv::Mat { } : image_.clone();
}

std::string ControllerAgent::cached_shell_output() const
{
    std::unique_lock lock(shell_output_mutex_);
    return shell_output_;
}

std::string ControllerAgent::get_uuid()
{
    return read_uuid(false);
}

bool ControllerAgent::get_resolution(int32_t& width, int32_t& height) const
{
    if (bindable_unit_ && !bindable_unit_->target_available()) {
        return false;
    }
    std::scoped_lock lock(image_mutex_);
    if (switching_target_ || image_raw_width_ == 0 || image_raw_height_ == 0) {
        return false;
    }

    width = image_raw_width_;
    height = image_raw_height_;
    return true;
}

json::object ControllerAgent::get_info() const
{
    return control_unit_->get_info();
}

MaaSinkId ControllerAgent::add_sink(MaaEventCallback callback, void* trans_arg)
{
    return notifier_.add_sink(callback, trans_arg);
}

void ControllerAgent::remove_sink(MaaSinkId sink_id)
{
    notifier_.remove_sink(sink_id);
}

void ControllerAgent::clear_sinks()
{
    notifier_.clear_sinks();
}

void ControllerAgent::post_stop()
{
    LogFunc;

    need_to_stop_ = true;

    if (action_runner_ && action_runner_->running()) {
        action_runner_->clear();
    }

    // A Win32 window can request a stop from inside SendMessage. The task worker
    // releases its input on exit, once the window procedure has returned.
    if (!bindable_unit_) {
        auto_release_pressed();
    }
    else if (!connected()) {
        // The tasker cannot queue its stop task after a legacy window disconnects.
        // Let the controller worker release any global input owned by the lost target.
        action_runner_->post({ .type = Action::Type::inactive });
    }
}

bool ControllerAgent::running() const
{
    return action_runner_ && action_runner_->running();
}

bool ControllerAgent::click(ClickParam p)
{
    auto id = post({ .type = Action::Type::click, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::long_press(LongPressParam p)
{
    auto id = post({ .type = Action::Type::long_press, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::swipe(SwipeParam p)
{
    auto id = post({ .type = Action::Type::swipe, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::multi_swipe(MultiSwipeParam p)
{
    auto id = post({ .type = Action::Type::multi_swipe, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::touch_down(TouchParam p)
{
    auto id = post({ .type = Action::Type::touch_down, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::touch_move(TouchParam p)
{
    auto id = post({ .type = Action::Type::touch_move, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::touch_up(TouchParam p)
{
    auto id = post({ .type = Action::Type::touch_up, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::relative_move(RelativeMoveParam p)
{
    auto id = post({ .type = Action::Type::relative_move, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::click_key(ClickKeyParam p)
{
    auto id = post({ .type = Action::Type::click_key, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::long_press_key(LongPressKeyParam p)
{
    auto id = post({ .type = Action::Type::long_press_key, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::key_down(ClickKeyParam p)
{
    auto id = post({ .type = Action::Type::key_down, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::key_up(ClickKeyParam p)
{
    auto id = post({ .type = Action::Type::key_up, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::input_text(InputTextParam p)
{
    auto id = post({ .type = Action::Type::input_text, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

cv::Mat ControllerAgent::screencap()
{
    auto id = post({ .type = Action::Type::screencap });
    if (wait(id) != MaaStatus_Succeeded) {
        return { };
    }
    return cached_image();
}

bool ControllerAgent::bind_target(const MAA_CTRL_UNIT_NS::BindTargetParam& target)
{
    auto id = post({ .type = Action::Type::bind_target, .param = target });
    if (id == MaaInvalidId) {
        return false;
    }

    // Finish an in-flight target switch before returning control to the pipeline.
    action_runner_->wait(id, true);
    return status(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::start_app(AppParam p)
{
    auto id = post({ .type = Action::Type::start_app, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::stop_app(AppParam p)
{
    auto id = post({ .type = Action::Type::stop_app, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::scroll(ScrollParam p)
{
    auto id = post({ .type = Action::Type::scroll, .param = std::move(p) });
    return wait(id) == MaaStatus_Succeeded;
}

bool ControllerAgent::shell(const std::string& cmd, std::string& output, int64_t timeout)
{
    ShellParam p { .cmd = cmd, .shell_timeout = timeout };
    auto id = post({ .type = Action::Type::shell, .param = std::move(p) });
    bool ret = wait(id) == MaaStatus_Succeeded;
    if (ret) {
        output = cached_shell_output();
    }
    return ret;
}

bool ControllerAgent::handle_inactive()
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = control_unit_->inactive();

    return ret;
}

MaaCtrlId ControllerAgent::post(Action action)
{
    // LogInfo << VAR(action.type) << VAR(action.param);

    if (!check_stop()) {
        return MaaInvalidId;
    }

    if (!action_runner_) {
        return MaaInvalidId;
    }
    return action_runner_->post(std::move(action));
}

MaaCtrlId ControllerAgent::post_notified(Action action)
{
    action.notify = true;
    return post(std::move(action));
}

bool ControllerAgent::handle_connect()
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = control_unit_->connect();

    read_uuid(true);

    return ret;
}

bool ControllerAgent::handle_bind_target(const MAA_CTRL_UNIT_NS::BindTargetParam& target)
{
    if (!bindable_unit_) {
        LogError << "Controller does not support BindTarget";
        return false;
    }

    std::unique_lock release_lock(target_release_mutex_, std::defer_lock);
    const auto before_switch = [&] {
        release_lock.lock();
        std::scoped_lock lock(image_mutex_);
        switching_target_ = true;
    };
    bool bound = bindable_unit_->bind_target(target, [this] { return need_to_stop_.load(); }, before_switch);
    // Window procedures can query the cache synchronously during backend cleanup.
    std::scoped_lock lock(image_mutex_);
    if (bound && switching_target_) {
        // The old backend has already released the inputs it actually pressed.
        std::scoped_lock pressed_lock(pressed_mutex_);
        held_contacts_.clear();
        auto_up_contacts_.clear();
        held_keys_.clear();
        auto_up_keys_.clear();
        image_.release();
        image_raw_width_ = 0;
        image_raw_height_ = 0;
        clear_target_image_size();
    }
    switching_target_ = false;
    return bound;
}

bool ControllerAgent::handle_click(const ClickParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    cv::Point point = preproc_touch_point(param.point);

    bool ret = true;
    if (control_unit_->get_features() & MaaControllerFeature_UseMouseDownAndUpInsteadOfClick) {
        ret &= dispatch_touch_down(param.contact, point, param.pressure, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        ret &= release_touch_if_held(param.contact);
    }
    else {
        ret &= control_unit_->click(point.x, point.y);
    }

    return ret;
}

bool ControllerAgent::handle_long_press(const LongPressParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    cv::Point point = preproc_touch_point(param.point);

    bool ret = true;
    if (control_unit_->get_features() & MaaControllerFeature_UseMouseDownAndUpInsteadOfClick) {
        ret &= dispatch_touch_down(param.contact, point, param.pressure, true);
        std::this_thread::sleep_for(std::chrono::milliseconds(param.duration));
        ret &= release_touch_if_held(param.contact);
    }
    else {
        LogWarn << "long press not supported, use click instead";
        ret &= control_unit_->click(point.x, point.y);
    }

    return ret;
}

bool ControllerAgent::handle_swipe(const SwipeParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    const bool use_touch_down_up = control_unit_->get_features() & MaaControllerFeature_UseMouseDownAndUpInsteadOfClick;
    if (!use_touch_down_up && !param.only_hover) {
        LogWarn << "touch not supported, use swipe instead. some features can not work";
    }

    cv::Point begin = preproc_touch_point(param.begin);
    bool ret = !param.end.empty();

    if (!param.only_hover && use_touch_down_up) {
        ret &= dispatch_touch_down(param.contact, begin, param.pressure, true);
    }

    for (size_t i = 0; i < param.end.size(); ++i) {
        if (need_to_stop_) {
            break;
        }

        const cv::Point& end = preproc_touch_point(param.end.at(i));
        const uint duration = param.duration.empty() ? 200 : (i < param.duration.size()) ? param.duration.at(i) : param.duration.back();
        const uint end_hold = param.end_hold.empty() ? 0 : (i < param.end_hold.size()) ? param.end_hold.at(i) : param.end_hold.back();

        if (param.only_hover || use_touch_down_up) {
            if (param.only_hover && i == 0 && !control_unit_->touch_move(param.contact, begin.x, begin.y, param.pressure)) {
                return false;
            }

            using Clock = std::chrono::steady_clock;
            const auto segment_duration = std::chrono::milliseconds(duration);
            const auto start = Clock::now();
            const auto deadline = start + segment_duration;
            for (auto now = start; now < deadline && !need_to_stop_; now = Clock::now()) {
                std::this_thread::sleep_until(std::min(now + kSwipeInterval, deadline));
                now = Clock::now();
                if (now >= deadline || need_to_stop_) {
                    break;
                }
                const auto point = interpolate_swipe_point(begin, end, now - start, segment_duration);
                ret &= control_unit_->touch_move(param.contact, point.x, point.y, param.pressure);
            }
            if (need_to_stop_) {
                break;
            }
            ret &= control_unit_->touch_move(param.contact, end.x, end.y, param.pressure);
        }
        else {
            ret &= control_unit_->swipe(begin.x, begin.y, end.x, end.y, duration);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(end_hold));
        if (need_to_stop_) {
            break;
        }

        begin = end;
    }

    if (!param.only_hover && use_touch_down_up) {
        ret &= release_touch_if_held(param.contact);
    }

    return ret;
}

bool ControllerAgent::handle_multi_swipe(const MultiSwipeParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    if (!(control_unit_->get_features() & MaaControllerFeature_UseMouseDownAndUpInsteadOfClick)) {
        LogError << "touch is not available";
        return false;
    }

    using Clock = std::chrono::steady_clock;

    struct Segment
    {
        cv::Point begin;
        cv::Point end;
        std::chrono::milliseconds duration;
        std::chrono::milliseconds end_hold;
    };

    enum class Phase
    {
        Begin,
        Moving,
        Holding,
    };

    struct ContactState
    {
        int contact = 0;
        std::vector<Segment> segments;
        size_t segment_index = 0;
        std::optional<size_t> previous;
        Phase phase = Phase::Begin;
        Clock::time_point segment_start;
        Clock::time_point next_event;
    };

    struct ContactWindow
    {
        int contact;
        std::chrono::milliseconds begin;
        std::chrono::milliseconds end;
        size_t index;
        auto operator<=>(const ContactWindow&) const = default;
    };

    std::vector<ContactState> contacts(param.swipes.size());
    std::vector<ContactWindow> windows;

    for (size_t s_i = 0; s_i < param.swipes.size(); ++s_i) {
        const SwipeParam& s = param.swipes.at(s_i);
        auto& state = contacts[s_i];
        state.contact = s.contact != 0 ? s.contact : static_cast<int>(s_i);
        const auto start = std::chrono::milliseconds(s.starting);
        auto finish = start;

        cv::Point begin = preproc_touch_point(s.begin);
        for (size_t e_i = 0; e_i < s.end.size(); ++e_i) {
            const cv::Point& end = preproc_touch_point(s.end.at(e_i));
            const uint duration = s.duration.empty() ? 200 : (e_i < s.duration.size()) ? s.duration.at(e_i) : s.duration.back();
            const uint end_hold = s.end_hold.empty() ? 0 : (e_i < s.end_hold.size()) ? s.end_hold.at(e_i) : s.end_hold.back();

            const auto& segment =
                state.segments.emplace_back(begin, end, std::chrono::milliseconds(duration), std::chrono::milliseconds(end_hold));
            finish += segment.duration + segment.end_hold;

            begin = end;
        }
        windows.emplace_back(state.contact, start, finish, s_i);
    }

    // Sort zero-duration paths first when a contact is reused at the same start time.
    std::ranges::sort(windows);
    for (size_t i = 1; i < windows.size(); ++i) {
        const auto& previous = windows[i - 1];
        const auto& current = windows[i];
        if (current.contact != previous.contact) {
            continue;
        }
        if (current.begin < previous.end) {
            LogError << "overlapping multi-swipe paths on the same contact" << VAR(current.contact) << VAR(previous.index)
                     << VAR(current.index);
            return false;
        }
        contacts[current.index].previous = previous.index;
    }

    const auto starting = Clock::now();
    for (size_t i = 0; i < contacts.size(); ++i) {
        contacts[i].next_event = starting + std::chrono::milliseconds(param.swipes[i].starting);
    }

    bool ret = !param.swipes.empty();
    while (!need_to_stop_) {
        auto wake_at = Clock::time_point::max();
        for (size_t i = 0; i < contacts.size() && !need_to_stop_; ++i) {
            auto& state = contacts[i];
            if (state.segment_index == state.segments.size()) {
                continue;
            }
            if (state.previous) {
                const auto& previous = contacts[*state.previous];
                if (previous.segment_index < previous.segments.size()) {
                    continue;
                }
            }
            const auto now = Clock::now();
            if (now < state.next_event) {
                wake_at = std::min(wake_at, state.next_event);
                continue;
            }

            const auto& s = param.swipes[i];
            const int contact = state.contact;
            const auto& segment = state.segments[state.segment_index];
            if (state.phase == Phase::Begin) {
                if (s.only_hover) {
                    ret &= control_unit_->touch_move(contact, segment.begin.x, segment.begin.y, s.pressure);
                }
                else {
                    ret &= dispatch_touch_down(contact, segment.begin, s.pressure, true);
                }
                state.phase = Phase::Moving;
                state.segment_start = Clock::now();
                state.next_event = state.segment_start + std::min(kSwipeInterval, segment.duration);
            }
            else if (state.phase == Phase::Holding) {
                if (++state.segment_index == state.segments.size()) {
                    if (!s.only_hover) {
                        ret &= release_touch_if_held(contact);
                    }
                    wake_at = now; // Another swipe may now reuse this contact.
                    continue;
                }
                state.phase = Phase::Moving;
                state.segment_start = state.next_event;
                state.next_event += std::min(kSwipeInterval, state.segments[state.segment_index].duration);
            }
            else if (now >= state.segment_start + segment.duration) {
                ret &= control_unit_->touch_move(contact, segment.end.x, segment.end.y, s.pressure);
                state.phase = Phase::Holding;
                state.next_event = Clock::now() + segment.end_hold;
            }
            else {
                const auto point = interpolate_swipe_point(segment.begin, segment.end, now - state.segment_start, segment.duration);
                ret &= control_unit_->touch_move(contact, point.x, point.y, s.pressure);
                state.next_event = std::min(now + kSwipeInterval, state.segment_start + segment.duration);
            }
            wake_at = std::min(wake_at, state.next_event);
        }
        if (need_to_stop_ || wake_at == Clock::time_point::max()) {
            break;
        }
        std::this_thread::sleep_until(std::min(wake_at, Clock::now() + kSwipeInterval));
    }

    if (need_to_stop_) {
        for (size_t i = 0; i < param.swipes.size(); ++i) {
            const SwipeParam& s = param.swipes.at(i);
            const auto& state = contacts.at(i);
            if (s.only_hover || state.phase == Phase::Begin || state.segment_index == state.segments.size()) {
                continue;
            }
            ret &= release_touch_if_held(state.contact);
        }
    }

    return ret;
}

bool ControllerAgent::handle_touch_down(const TouchParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    cv::Point point = preproc_touch_point(param.point);
    return dispatch_touch_down(param.contact, point, param.pressure, param.auto_up);
}

bool ControllerAgent::handle_touch_move(const TouchParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    cv::Point point = preproc_touch_point(param.point);
    bool ret = control_unit_->touch_move(param.contact, point.x, point.y, param.pressure);

    return ret;
}

bool ControllerAgent::handle_touch_up(const TouchParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    take_touch(param.contact);
    bool ret = control_unit_->touch_up(param.contact);

    return ret;
}

bool ControllerAgent::handle_relative_move(const RelativeMoveParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    if (auto unit = std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::RelativeMovableUnit>(control_unit_)) {
        return unit->relative_move(param.dx, param.dy);
    }

    LogError << "Relative move is not supported for this controller type";
    return false;
}

bool ControllerAgent::handle_click_key(const ClickKeyParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = !param.keycode.empty();

    bool use_key_down_up = control_unit_->get_features() & MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick;

    for (const auto& keycode : param.keycode) {
        if (need_to_stop_) {
            break;
        }

        if (use_key_down_up) {
            remember_key_down(keycode, true);
            ret &= control_unit_->key_down(keycode);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            ret &= release_key_if_held(keycode);
        }
        else {
            ret &= control_unit_->click_key(keycode);
        }
    }

    return ret;
}

bool ControllerAgent::handle_long_press_key(const LongPressKeyParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = !param.keycode.empty();

    bool use_key_down_up = control_unit_->get_features() & MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick;

    for (const auto& keycode : param.keycode) {
        if (need_to_stop_) {
            break;
        }

        if (use_key_down_up) {
            remember_key_down(keycode, true);
            ret &= control_unit_->key_down(keycode);
            std::this_thread::sleep_for(std::chrono::milliseconds(param.duration));
            ret &= release_key_if_held(keycode);
        }
        else {
            LogWarn << "long press key not supported, use click instead";
            ret &= control_unit_->click_key(keycode);
        }
    }

    return ret;
}

bool ControllerAgent::handle_input_text(const InputTextParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = control_unit_->input_text(param.text);

    return ret;
}

bool ControllerAgent::handle_screencap()
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    cv::Mat raw_image;
    bool screencaped = control_unit_->screencap(raw_image);
    if (!screencaped) {
        LogError << "controller screencap failed";
        return false;
    }

    bool ret = postproc_screenshot(raw_image);

    return ret;
}

bool ControllerAgent::handle_start_app(const AppParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = control_unit_->start_app(param.package);

    return ret;
}

bool ControllerAgent::handle_stop_app(const AppParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = control_unit_->stop_app(param.package);

    return ret;
}

bool ControllerAgent::handle_key_down(const ClickKeyParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = !param.keycode.empty();

    for (const auto& keycode : param.keycode) {
        if (need_to_stop_) {
            break;
        }

        remember_key_down(keycode, param.auto_up);
        ret &= control_unit_->key_down(keycode);

        if (param.auto_up && need_to_stop_) {
            ret &= release_key_if_held(keycode);
            break;
        }
    }

    return ret;
}

bool ControllerAgent::handle_key_up(const ClickKeyParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    bool ret = !param.keycode.empty();

    for (const auto& keycode : param.keycode) {
        take_key(keycode);
        ret &= control_unit_->key_up(keycode);
    }

    return ret;
}

bool ControllerAgent::handle_scroll(const ScrollParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    cv::Point point = preproc_touch_point(param.point);
    if (!control_unit_->touch_move(0, point.x, point.y, 0)) {
        LogWarn << "Failed to move to scroll position" << VAR(point);
    }

    if (auto unit = std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::ScrollableUnit>(control_unit_)) {
        return unit->scroll(param.dx, param.dy);
    }

    LogError << "Scroll is not supported for this controller type";
    return false;
}

bool ControllerAgent::handle_shell(const ShellParam& param)
{
    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    std::string output;
    auto timeout = param.shell_timeout < 0 ? std::chrono::milliseconds::max() : std::chrono::milliseconds(param.shell_timeout);

    auto unit = std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::ShellableUnit>(control_unit_);
    if (!unit) {
        LogError << "Shell is not supported for this controller type";
        return false;
    }

    bool ret = unit->shell(param.cmd, output, timeout);

    if (ret) {
        std::unique_lock lock(shell_output_mutex_);
        shell_output_ = std::move(output);
    }

    return ret;
}

bool ControllerAgent::check_stop()
{
    if (!need_to_stop_) {
        return true;
    }

    if (running()) {
        LogError << "stopping, ignore new post";
        return false;
    }

    need_to_stop_ = false;
    return true;
}

bool ControllerAgent::dispatch_touch_down(int contact, const cv::Point& point, int pressure, bool auto_up)
{
    {
        std::unique_lock lock(pressed_mutex_);
        held_contacts_.insert(contact);
        // A stop may run inside the controller callback, before the device receives the down.
        auto_up_contacts_.erase(contact);
    }
    bool ret = control_unit_->touch_down(contact, point.x, point.y, pressure);
    if (!auto_up) {
        return ret;
    }
    {
        std::unique_lock lock(pressed_mutex_);
        auto_up_contacts_.insert(contact);
    }
    if (need_to_stop_) {
        ret &= release_touch_if_held(contact);
    }
    return ret;
}

bool ControllerAgent::take_touch(int contact)
{
    std::unique_lock lock(pressed_mutex_);
    auto_up_contacts_.erase(contact);
    return held_contacts_.erase(contact) > 0;
}

bool ControllerAgent::release_touch_if_held(int contact)
{
    if (!take_touch(contact)) {
        return true;
    }

    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    return control_unit_->touch_up(contact);
}

void ControllerAgent::remember_key_down(int keycode, bool auto_up)
{
    std::unique_lock lock(pressed_mutex_);
    held_keys_.insert(keycode);
    if (auto_up) {
        auto_up_keys_.insert(keycode);
    }
    else {
        auto_up_keys_.erase(keycode);
    }
}

bool ControllerAgent::take_key(int keycode)
{
    std::unique_lock lock(pressed_mutex_);
    auto_up_keys_.erase(keycode);
    return held_keys_.erase(keycode) > 0;
}

bool ControllerAgent::release_key_if_held(int keycode)
{
    if (!take_key(keycode)) {
        return true;
    }

    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    return control_unit_->key_up(keycode);
}

void ControllerAgent::auto_release_pressed()
{
    // Keep task cleanup on the same target as its down events.
    std::unique_lock release_lock(target_release_mutex_, std::defer_lock);
    if (bindable_unit_) {
        release_lock.lock();
    }

    std::set<int> contacts;
    std::set<int> keys;
    {
        std::scoped_lock lock(pressed_mutex_);
        if (held_contacts_.empty() && held_keys_.empty()) {
            return;
        }
        // A lost target cannot receive a later explicit release from the task.
        const bool all = bindable_unit_ && !bindable_unit_->target_available();
        contacts.swap(all ? held_contacts_ : auto_up_contacts_);
        keys.swap(all ? held_keys_ : auto_up_keys_);
        if (all) {
            auto_up_contacts_.clear();
            auto_up_keys_.clear();
        }
        else {
            for (int contact : contacts) {
                held_contacts_.erase(contact);
            }
            for (int keycode : keys) {
                held_keys_.erase(keycode);
            }
        }
    }

    if (contacts.empty() && keys.empty()) {
        return;
    }

    LogInfo << "auto release pressed" << VAR(contacts) << VAR(keys);

    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return;
    }

    for (int contact : contacts) {
        control_unit_->touch_up(contact);
    }
    for (int keycode : keys) {
        control_unit_->key_up(keycode);
    }
}

bool ControllerAgent::run_action(typename AsyncRunner<Action>::Id id, Action action)
{
    bool ret = false;
    const bool notify = action.notify;

    const json::value cb_detail = {
        { "ctrl_id", id },
        { "uuid", get_uuid() },
        { "action", action.type },
        { "param", action.param },
        { "info", control_unit_->get_info() },
    };

    // LogInfo << cb_detail.to_string();

    if (notify) {
        notifier_.notify(this, MaaMsg_Controller_Action_Starting, cb_detail);
    }

    switch (action.type) {
    case Action::Type::connect:
        ret = handle_connect();
        break;

    case Action::Type::bind_target:
        ret = handle_bind_target(std::get<MAA_CTRL_UNIT_NS::BindTargetParam>(action.param));
        break;

    case Action::Type::click:
        ret = handle_click(std::get<ClickParam>(action.param));
        break;
    case Action::Type::long_press:
        ret = handle_long_press(std::get<LongPressParam>(action.param));
        break;
    case Action::Type::swipe:
        ret = handle_swipe(std::get<SwipeParam>(action.param));
        break;
    case Action::Type::multi_swipe:
        ret = handle_multi_swipe(std::get<MultiSwipeParam>(action.param));
        break;

    case Action::Type::touch_down:
        ret = handle_touch_down(std::get<TouchParam>(action.param));
        break;
    case Action::Type::touch_move:
        ret = handle_touch_move(std::get<TouchParam>(action.param));
        break;
    case Action::Type::touch_up:
        ret = handle_touch_up(std::get<TouchParam>(action.param));
        break;

    case Action::Type::click_key:
        ret = handle_click_key(std::get<ClickKeyParam>(action.param));
        break;
    case Action::Type::long_press_key:
        ret = handle_long_press_key(std::get<LongPressKeyParam>(action.param));
        break;
    case Action::Type::input_text:
        ret = handle_input_text(std::get<InputTextParam>(action.param));
        break;

    case Action::Type::key_down:
        ret = handle_key_down(std::get<ClickKeyParam>(action.param));
        break;

    case Action::Type::key_up:
        ret = handle_key_up(std::get<ClickKeyParam>(action.param));
        break;

    case Action::Type::screencap:
        ret = handle_screencap();
        break;

    case Action::Type::start_app:
        ret = handle_start_app(std::get<AppParam>(action.param));
        break;
    case Action::Type::stop_app:
        ret = handle_stop_app(std::get<AppParam>(action.param));
        break;

    case Action::Type::scroll:
        ret = handle_scroll(std::get<ScrollParam>(action.param));
        break;

    case Action::Type::shell:
        ret = handle_shell(std::get<ShellParam>(action.param));
        break;

    case Action::Type::relative_move:
        ret = handle_relative_move(std::get<RelativeMoveParam>(action.param));
        break;

    case Action::Type::inactive:
        ret = handle_inactive();
        break;

    default:
        LogError << "Unknown action type" << VAR(static_cast<int>(action.type));
        ret = false;
    }

    if (ret && notify) {
        notifier_.notify(this, MaaMsg_Controller_Action_Succeeded, cb_detail);
    }
    else if (!ret) {
        notifier_.notify(this, MaaMsg_Controller_Action_Failed, cb_detail);
    }

    return ret;
}

cv::Point ControllerAgent::preproc_touch_point(const cv::Point& p)
{
    if (control_unit_ && control_unit_->get_features() & MaaControllerFeature_NoScalingTouchPoints) {
        return p;
    }

    std::unique_lock lock(image_mutex_);
    if (image_target_width_ == 0 || image_target_height_ == 0) {
        LogWarn << "Invalid image target size" << VAR(image_target_width_) << VAR(image_target_height_);

        lock.unlock();
        if (!init_scale_info()) {
            return { };
        }
        lock.lock();
        if (image_target_width_ == 0 || image_target_height_ == 0) {
            return { };
        }
    }

    double scale_width = static_cast<double>(image_raw_width_) / image_target_width_;
    double scale_height = static_cast<double>(image_raw_height_) / image_target_height_;

    int proced_x = static_cast<int>(std::round(p.x * scale_width));
    int proced_y = static_cast<int>(std::round(p.y * scale_height));

    return { proced_x, proced_y };
}

bool ControllerAgent::postproc_screenshot(const cv::Mat& raw)
{
    std::scoped_lock lock(image_mutex_);
    if (raw.empty()) {
        image_ = cv::Mat();
        LogError << "Empty screenshot";
        return false;
    }

    if (raw.cols != image_raw_width_ || raw.rows != image_raw_height_ || image_target_width_ == 0 || image_target_height_ == 0) {
        LogInfo << "Resolution changed" << VAR(raw.cols) << VAR(raw.rows) << VAR(image_raw_width_) << VAR(image_raw_height_);

        image_raw_width_ = raw.cols;
        image_raw_height_ = raw.rows;

        if (!calc_target_image_size()) {
            image_ = cv::Mat();
            LogError << "Invalid target image size";
            return false;
        }
    }

    cv::resize(raw, image_, { image_target_width_, image_target_height_ }, 0, 0, image_resize_method_);
    return !image_.empty();
}

bool ControllerAgent::calc_target_image_size()
{
    if (image_raw_width_ == 0 || image_raw_height_ == 0) {
        LogError << "Invalid image raw size";
        return false;
    }

    if (image_use_raw_size_) {
        LogDebug << "image_use_raw_size_" << VAR(image_raw_width_) << VAR(image_raw_height_);
        image_target_width_ = image_raw_width_;
        image_target_height_ = image_raw_height_;
        return true;
    }

    if (image_target_expand_width_ > 0 && image_target_expand_height_ > 0) {
        double sx = static_cast<double>(image_target_expand_width_) / image_raw_width_;
        double sy = static_cast<double>(image_target_expand_height_) / image_raw_height_;
        double scale = std::max(sx, sy);
        image_target_width_ = static_cast<int>(std::round(image_raw_width_ * scale));
        image_target_height_ = static_cast<int>(std::round(image_raw_height_ * scale));
        LogInfo << "expand" << VAR(scale) << VAR(image_target_width_) << VAR(image_target_height_);
        return true;
    }

    if (image_target_long_side_ == 0 && image_target_short_side_ == 0) {
        LogError << "Invalid image target size";
        return false;
    }

    LogDebug << "Re-calc image target size:" << VAR(image_target_long_side_) << VAR(image_target_short_side_) << VAR(image_raw_width_)
             << VAR(image_raw_height_);

    double scale = static_cast<double>(image_raw_width_) / image_raw_height_;

    if (image_target_short_side_ != 0) {
        if (image_raw_width_ > image_raw_height_) {
            image_target_width_ = static_cast<int>(std::round(image_target_short_side_ * scale));
            image_target_height_ = image_target_short_side_;
        }
        else {
            image_target_width_ = image_target_short_side_;
            image_target_height_ = static_cast<int>(std::round(image_target_short_side_ / scale));
        }
    }
    else { // image_target_long_side_ != 0
        if (image_raw_width_ > image_raw_height_) {
            image_target_width_ = image_target_long_side_;
            image_target_height_ = static_cast<int>(std::round(image_target_long_side_ / scale));
        }
        else {
            image_target_width_ = static_cast<int>(std::round(image_target_long_side_ * scale));
            image_target_height_ = image_target_long_side_;
        }
    }

    LogInfo << VAR(image_target_width_) << VAR(image_target_height_);
    return true;
}

void ControllerAgent::clear_target_image_size()
{
    LogDebug;

    image_target_width_ = 0;
    image_target_height_ = 0;
}

std::string ControllerAgent::read_uuid(bool refresh)
{
    {
        std::scoped_lock lock(uuid_mutex_);
        if (!refresh && !uuid_cache_.empty()) {
            return uuid_cache_;
        }
    }

    // Custom controllers may dispatch this callback to the caller's event loop.
    std::string uuid;
    if (control_unit_) {
        control_unit_->request_uuid(uuid);
    }
    std::scoped_lock lock(uuid_mutex_);
    if (refresh || uuid_cache_.empty()) {
        uuid_cache_ = std::move(uuid);
    }
    return uuid_cache_;
}

bool ControllerAgent::init_scale_info()
{
    // 实际是通过 postproc_screenshot 初始化的
    return handle_screencap();
}

bool ControllerAgent::set_image_target_long_side(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != sizeof(int32_t)) {
        LogError << "invalid value size: " << val_size;
        return false;
    }
    std::scoped_lock lock(image_mutex_);
    image_target_long_side_ = *reinterpret_cast<const int32_t*>(value);
    image_target_short_side_ = 0;
    image_target_expand_width_ = 0;
    image_target_expand_height_ = 0;

    clear_target_image_size();

    LogInfo << "image_target_width_ = " << image_target_long_side_;
    return true;
}

bool ControllerAgent::set_image_target_short_side(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != sizeof(int32_t)) {
        LogError << "invalid value size: " << val_size;
        return false;
    }
    std::scoped_lock lock(image_mutex_);
    image_target_long_side_ = 0;
    image_target_short_side_ = *reinterpret_cast<const int32_t*>(value);
    image_target_expand_width_ = 0;
    image_target_expand_height_ = 0;

    clear_target_image_size();

    LogInfo << "image_target_height_ = " << image_target_short_side_;
    return true;
}

bool ControllerAgent::set_image_target_expand(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != sizeof(int32_t) * 2) {
        LogError << "invalid value size: " << val_size;
        return false;
    }
    auto* arr = reinterpret_cast<const int32_t*>(value);
    if (arr[0] <= 0 || arr[1] <= 0) {
        LogError << "invalid expand size" << VAR(arr[0]) << VAR(arr[1]);
        return false;
    }
    std::scoped_lock lock(image_mutex_);
    image_target_expand_width_ = arr[0];
    image_target_expand_height_ = arr[1];
    image_target_long_side_ = 0;
    image_target_short_side_ = 0;

    clear_target_image_size();

    LogInfo << VAR(image_target_expand_width_) << VAR(image_target_expand_height_);
    return true;
}

bool ControllerAgent::set_image_use_raw_size(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != sizeof(bool)) {
        LogError << "invalid value size: " << val_size;
        return false;
    }
    std::scoped_lock lock(image_mutex_);
    image_use_raw_size_ = *reinterpret_cast<const bool*>(value);

    clear_target_image_size();

    return true;
}

bool ControllerAgent::set_mouse_lock_follow_option(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != sizeof(bool)) {
        LogError << "invalid value size: " << val_size;
        return false;
    }

    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    auto win32_unit = std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::Win32ControlUnitAPI>(control_unit_);
    if (!win32_unit) {
        LogError << "Mouse lock follow is only supported for Win32 controllers.";
        return false;
    }

    bool enabled = *reinterpret_cast<const bool*>(value);
    return win32_unit->set_mouse_lock_follow(enabled);
}

bool ControllerAgent::set_screenshot_resize_method(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != sizeof(int32_t)) {
        LogError << "invalid value size: " << val_size;
        return false;
    }

    auto raw = *reinterpret_cast<const int32_t*>(value);
    // valid range: cv::INTER_NEAREST(0) ~ cv::INTER_LANCZOS4(4)
    if (raw < cv::INTER_NEAREST || raw > cv::INTER_LANCZOS4) {
        LogError << "invalid resize method: " << raw;
        return false;
    }

    std::scoped_lock lock(image_mutex_);
    image_resize_method_ = raw;
    LogInfo << "image_resize_method_ = " << image_resize_method_;
    return true;
}

bool ControllerAgent::set_background_managed_keys_option(MaaOptionValue value, MaaOptionValueSize val_size)
{
    LogDebug;

    if (val_size != 0 && val_size % sizeof(int32_t) != 0) {
        LogError << "invalid value size: " << val_size;
        return false;
    }

    if (!control_unit_) {
        LogError << "control_unit_ is nullptr";
        return false;
    }

    auto win32_unit = std::dynamic_pointer_cast<MAA_CTRL_UNIT_NS::Win32ControlUnitAPI>(control_unit_);
    if (!win32_unit) {
        LogError << "Background managed keys is only supported for Win32 controllers.";
        return false;
    }

    size_t count = val_size / sizeof(int32_t);
    auto keycodes = reinterpret_cast<const int32_t*>(value);

    return win32_unit->set_background_managed_keys_option(keycodes, count);
}

MAA_CTRL_NS_END
