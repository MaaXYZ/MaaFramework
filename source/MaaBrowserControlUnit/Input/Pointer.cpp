#include "Manager/BrowserControlUnitMgr.h"

#include <array>

MAA_CTRL_UNIT_NS_BEGIN

bool BrowserControlUnitMgr::mouse_event(const std::string& type, int contact, cv::Point2d point)
{
    constexpr std::array buttons { "left", "right", "middle" };
    if (contact < 0 || contact >= static_cast<int>(buttons.size())) {
        return false;
    }
    const int mask = 1 << contact;
    const bool held = (buttons_ & mask) != 0;
    const bool move = type == "mouseMoved";
    if (!move && (type == "mousePressed") == held) {
        return false;
    }
    int next = move ? buttons_ : buttons_ ^ mask;
    if (!dispatch(
            "Input.dispatchMouseEvent",
            {
                { "type", type },
                { "x", point.x },
                { "y", point.y },
                { "button", move && !held ? "none" : buttons[contact] },
                { "buttons", next },
                { "clickCount", move ? 0 : 1 },
                { "modifiers", modifiers_ },
            })) {
        return false;
    }
    cursor_ = point;
    buttons_ = next;
    return true;
}

bool BrowserControlUnitMgr::touch_event(const std::string& type, int contact, cv::Point2d point)
{
    if (contact < 0 || contact >= 10 || (type == "touchStart") == touches_.contains(contact)) {
        return false;
    }
    // Chrome tracks the other contacts by ID. An empty touchEnd would release all of them.
    json::object changed { { "id", contact }, { "x", point.x }, { "y", point.y } };
    if (!dispatch(
            "Input.dispatchTouchEvent",
            {
                { "type", type },
                { "touchPoints", json::array { changed } },
                { "modifiers", modifiers_ },
            })) {
        return false;
    }
    if (type == "touchEnd") {
        touches_.erase(contact);
    }
    else {
        touches_[contact] = point;
    }
    return true;
}

bool BrowserControlUnitMgr::touch_down(int contact, int x, int y, int)
{
    std::scoped_lock lock(mutex_);
    if (!scale_) {
        return false;
    }
    cv::Point2d point { x * scale_, y * scale_ };
    return input_method_ == MaaBrowserInputMethod_Mouse ? mouse_event("mousePressed", contact, point)
                                                        : touch_event("touchStart", contact, point);
}

bool BrowserControlUnitMgr::touch_move(int contact, int x, int y, int)
{
    std::scoped_lock lock(mutex_);
    if (!scale_) {
        return false;
    }
    cv::Point2d point { x * scale_, y * scale_ };
    if (input_method_ == MaaBrowserInputMethod_Mouse) {
        return mouse_event("mouseMoved", contact, point);
    }
    if (contact == 0 && touches_.empty()) {
        // Scroll positions the cursor with a hover before dispatching the wheel.
        return mouse_event("mouseMoved", contact, point);
    }
    return touch_event("touchMove", contact, point);
}

bool BrowserControlUnitMgr::touch_up(int contact)
{
    std::scoped_lock lock(mutex_);
    if (input_method_ == MaaBrowserInputMethod_Mouse) {
        return mouse_event("mouseReleased", contact, cursor_);
    }
    auto it = touches_.find(contact);
    return it != touches_.end() && touch_event("touchEnd", contact, it->second);
}

bool BrowserControlUnitMgr::scroll(int dx, int dy)
{
    std::scoped_lock lock(mutex_);
    if (!scale_) {
        return false;
    }
    return dispatch(
        "Input.dispatchMouseEvent",
        {
            { "type", "mouseWheel" },
            { "x", cursor_.x },
            { "y", cursor_.y },
            { "deltaX", dx },
            { "deltaY", -static_cast<double>(dy) },
            { "modifiers", modifiers_ },
        });
}

MAA_CTRL_UNIT_NS_END
