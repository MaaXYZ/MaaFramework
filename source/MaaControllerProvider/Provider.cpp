#include "Provider.h"

#include <bitset>

namespace maa_provider
{
namespace
{
class Desktop
{
public:
    explicit Desktop(MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit)
        : unit_(unit)
    {
    }

    ~Desktop()
    {
        for (size_t i = 0; i < contacts_.size(); ++i) {
            if (contacts_[i]) {
                unit_.touch_up(static_cast<int>(i));
            }
        }
        for (size_t i = 0; i < keys_.size(); ++i) {
            if (keys_[i]) {
                unit_.key_up(static_cast<int>(i));
            }
        }
        unit_.inactive();
    }

    bool dispatch(MAA_AGENT_NS::ControlTransport& transport, const MAA_AGENT_NS::ControlRequest& request, json::value& result)
    {
        const auto& op = request.op;
        const auto& args = request.args;
        if (op == "screencap") {
            cv::Mat image;
            if (!unit_.screencap(image) || image.empty() || image.type() != CV_8UC3) {
                return false;
            }
            auto uuid = transport.send_image(image);
            if (uuid.empty()) {
                return false;
            }
            result["image"] = std::move(uuid);
            return true;
        }
        if (op == "start_app" || op == "input_text") {
            const auto text = args.find<std::string>(op == "start_app" ? "intent" : "text");
            return text && text->find('\0') == std::string::npos && (op == "start_app" ? unit_.start_app(*text) : unit_.input_text(*text));
        }
        if (op == "click") {
            const auto x = args.find<int>("x"), y = args.find<int>("y");
            return x && y && unit_.click(*x, *y);
        }
        if (op == "swipe") {
            const auto x1 = args.find<int>("x1"), y1 = args.find<int>("y1"), x2 = args.find<int>("x2"), y2 = args.find<int>("y2");
            const auto duration = args.find<int>("duration");
            return x1 && y1 && x2 && y2 && duration && unit_.swipe(*x1, *y1, *x2, *y2, *duration);
        }
        if (op == "touch_down" || op == "touch_move" || op == "touch_up") {
            return touch(op, args);
        }
        if (op == "click_key" || op == "key_down" || op == "key_up") {
            return key(op, args);
        }
        if (op == "relative_move" || op == "scroll") {
            const auto dx = args.find<int>("dx"), dy = args.find<int>("dy");
            return dx && dy && (op == "scroll" ? unit_.scroll(*dx, *dy) : unit_.relative_move(*dx, *dy));
        }
        return op == "inactive" && unit_.inactive();
    }

private:
    bool touch(const std::string& op, const json::value& args)
    {
        const auto contact = args.find<int>("contact");
        if (!contact || *contact < 0 || static_cast<size_t>(*contact) >= contacts_.size()) {
            return false;
        }
        if (op == "touch_up") {
            if (!unit_.touch_up(*contact)) {
                return false;
            }
            contacts_.reset(*contact);
            return true;
        }
        const auto x = args.find<int>("x"), y = args.find<int>("y"), pressure = args.find<int>("pressure");
        if (!x || !y || !pressure) {
            return false;
        }
        if (op == "touch_move") {
            return unit_.touch_move(*contact, *x, *y, *pressure);
        }
        if (!unit_.touch_down(*contact, *x, *y, *pressure)) {
            return false;
        }
        contacts_.set(*contact);
        return true;
    }

    bool key(const std::string& op, const json::value& args)
    {
        const auto k = args.find<int>("key");
        if (!k || *k <= 0 || static_cast<size_t>(*k) >= keys_.size()) {
            return false;
        }
        if (op == "click_key") {
            return unit_.click_key(*k);
        }
        const bool down = op == "key_down";
        if (!(down ? unit_.key_down(*k) : unit_.key_up(*k))) {
            return false;
        }
        keys_.set(*k, down);
        return true;
    }

    MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit_;
    std::bitset<5> contacts_; // Left, right, middle, X1, X2.
    std::bitset<256> keys_;   // Windows virtual-key codes.
};
} // namespace

bool can_capture_desktop(MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit)
{
    // A windowless Win32 backend can connect in host-only mode if capture initialization failed.
    cv::Mat probe;
    return unit.screencap(probe) && !probe.empty() && probe.type() == CV_8UC3;
}

bool serve(
    MAA_AGENT_NS::ControlTransport& transport,
    MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit,
    const std::string& token,
    const std::string& desktop_uuid,
    const std::function<bool()>& stopped)
{
    const auto first = transport.receive_request(stopped);
    if (!first) {
        return stopped && stopped();
    }
    if (first->op != "connect" || first->args.find<int>("version") != 1 || first->args.find<std::string>("token") != token
        || (!unit.connected() && !unit.connect()) || !can_capture_desktop(unit)) {
        transport.reply(*first, false);
        return false;
    }
    Desktop desktop(unit);
    if (!transport.reply(*first, true, json::object { { "uuid", desktop_uuid }, { "features", std::to_string(unit.get_features()) } })) {
        return false;
    }
    while (auto request = transport.receive_request(stopped)) {
        json::value result = json::object {};
        const bool ok = desktop.dispatch(transport, *request, result);
        if (!transport.reply(*request, ok, std::move(result))) {
            return false;
        }
    }
    return true;
}
} // namespace maa_provider
