#include "Manager/BrowserControlUnitMgr.h"

#include <format>

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
struct Key
{
    std::string key;
    std::string code;
    int modifier = 0;
    std::string text;
};

Key describe_key(int vk, bool shift)
{
    if (vk >= 'A' && vk <= 'Z') {
        std::string letter(1, static_cast<char>(shift ? vk : vk + 'a' - 'A'));
        return { letter, std::format("Key{}", static_cast<char>(vk)), 0, letter };
    }
    if (vk >= '0' && vk <= '9') {
        std::string digit(1, shift ? ")!@#$%^&*("[vk - '0'] : static_cast<char>(vk));
        return { digit, std::format("Digit{}", vk - '0'), 0, digit };
    }
    if (vk >= 112 && vk <= 135) {
        auto name = std::format("F{}", vk - 111);
        return { name, name };
    }
    static const std::map<int, Key> special {
        { 8, { "Backspace", "Backspace" } },
        { 9, { "Tab", "Tab" } },
        { 13, { "Enter", "Enter", 0, "\r" } },
        { 16, { "Shift", "ShiftLeft", 8 } },
        { 17, { "Control", "ControlLeft", 2 } },
        { 18, { "Alt", "AltLeft", 1 } },
        { 27, { "Escape", "Escape" } },
        { 32, { " ", "Space", 0, " " } },
        { 33, { "PageUp", "PageUp" } },
        { 34, { "PageDown", "PageDown" } },
        { 35, { "End", "End" } },
        { 36, { "Home", "Home" } },
        { 37, { "ArrowLeft", "ArrowLeft" } },
        { 38, { "ArrowUp", "ArrowUp" } },
        { 39, { "ArrowRight", "ArrowRight" } },
        { 40, { "ArrowDown", "ArrowDown" } },
        { 45, { "Insert", "Insert" } },
        { 46, { "Delete", "Delete" } },
        { 91, { "Meta", "MetaLeft", 4 } },
    };
    auto it = special.find(vk);
    return it == special.end() ? Key { } : it->second;
}
} // namespace

bool BrowserControlUnitMgr::key_event(int key, bool down)
{
    std::scoped_lock lock(mutex_);
    auto desc = describe_key(key, (modifiers_ & 8) != 0);
    if (desc.key.empty()) {
        return false;
    }

    int next = down ? modifiers_ | desc.modifier : modifiers_ & ~desc.modifier;
    bool printable = down && (next & ~8) == 0 && !desc.text.empty();
    json::object params {
        { "type", down ? (printable ? "keyDown" : "rawKeyDown") : "keyUp" },
        { "windowsVirtualKeyCode", key },
        { "key", desc.key },
        { "code", desc.code },
        { "modifiers", next },
    };
    if (printable) {
        params["text"] = desc.text;
    }
    if (!dispatch("Input.dispatchKeyEvent", std::move(params))) {
        return false;
    }
    modifiers_ = next;
    return true;
}

bool BrowserControlUnitMgr::key_down(int key)
{
    return key_event(key, true);
}

bool BrowserControlUnitMgr::key_up(int key)
{
    return key_event(key, false);
}

bool BrowserControlUnitMgr::input_text(const std::string& text)
{
    std::scoped_lock lock(mutex_);
    return dispatch("Input.insertText", { { "text", text } });
}

MAA_CTRL_UNIT_NS_END
