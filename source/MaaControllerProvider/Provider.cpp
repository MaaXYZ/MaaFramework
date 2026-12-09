#include "Provider.h"

#include <bitset>
#include <cstdlib>
#include <mutex>
#include <thread>

#include "MaaUtils/Encoding.h"
#include "Utils/Win32Process.hpp"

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
        release_inputs();
        unit_.inactive();
    }

    void release_inputs()
    {
        std::scoped_lock lock(input_mutex_);
        if (closing_) {
            return;
        }
        closing_ = true;
        for (size_t i = 0; i < contacts_.size(); ++i) {
            if (!contacts_[i]) {
                continue;
            }
            unit_.touch_up(static_cast<int>(i));
        }
        for (size_t i = 0; i < keys_.size(); ++i) {
            if (!keys_[i]) {
                continue;
            }
            unit_.key_up(static_cast<int>(i));
        }
    }

    bool dispatch(MAA_AGENT_NS::ControlTransport& transport, const MAA_AGENT_NS::ControlRequest& request, json::value& result)
    {
        const auto& op = request.op;
        const auto& args = request.args;
        if (op == "screencap") {
            return screencap(transport, result);
        }
        if (op == "start_app") {
            const auto intent = args.find<std::string>("intent");
            return intent && intent->find('\0') == std::string::npos && unit_.start_app(*intent);
        }
        if (op == "stop_app") {
            const auto intent = args.find<std::string>("intent");
            DWORD session = 0;
            return intent && !intent->empty() && intent->find('\0') == std::string::npos
                   && ProcessIdToSessionId(GetCurrentProcessId(), &session)
                   && maa::win32::stop_processes_by_name(MaaNS::to_u16(*intent), session);
        }
        std::scoped_lock lock(input_mutex_);
        if (closing_) {
            return false;
        }
        if (op == "input_text") {
            const auto text = args.find<std::string>("text");
            return text && text->find('\0') == std::string::npos && unit_.input_text(*text);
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
    bool screencap(MAA_AGENT_NS::ControlTransport& transport, json::value& result)
    {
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
    std::mutex input_mutex_;
    bool closing_ = false;
    std::bitset<5> contacts_; // Left, right, middle, X1, X2.
    std::bitset<256> keys_;   // Windows virtual-key codes.
};

void watch_launcher(std::stop_token finished, Desktop& desktop, const std::function<bool()>& stopped)
{
    using namespace std::chrono_literals;
    while (!finished.stop_requested() && !stopped()) {
        std::this_thread::sleep_for(50ms);
    }
    if (finished.stop_requested()) {
        return;
    }
    desktop.release_inputs();
    // A native operation (for example, an elevation dialog) can outlive the launcher.
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!finished.stop_requested() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(50ms);
    }
    if (finished.stop_requested()) {
        return;
    }
    std::_Exit(EXIT_SUCCESS);
}
} // namespace

bool can_capture_desktop(MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit)
{
    // A windowless Win32 backend can connect in host-only mode if capture initialization failed.
    cv::Mat probe;
    return unit.screencap(probe) && !probe.empty() && probe.type() == CV_8UC3;
}

bool serve(
    std::unique_ptr<MAA_AGENT_NS::ControlTransport> transport,
    MAA_CTRL_UNIT_NS::Win32ControlUnitAPI& unit,
    const std::string& token,
    const std::string& desktop_uuid,
    const std::function<bool()>& stopped)
{
    Desktop desktop(unit);
    std::jthread watcher;
    if (stopped) {
        watcher = std::jthread(watch_launcher, std::ref(desktop), std::cref(stopped));
    }
    std::optional<MAA_AGENT_NS::ControlRequest> first;
    while (transport) {
        first = transport->receive_request();
        if (stopped && stopped()) {
            return true;
        }
        if (first && first->op == "connect" && first->args.find<int>("version") == 1 && first->args.find<std::string>("token") == token) {
            break;
        }
        if (first) {
            transport->reply(*first, false);
        }
        transport = transport->retry_listener();
    }
    if (!transport) {
        return stopped && stopped();
    }
    transport->accept_peer();
    if ((!unit.connected() && !unit.connect()) || !can_capture_desktop(unit)) {
        transport->reply(*first, false);
        return false;
    }
    if (!transport->reply(*first, true, json::object { { "uuid", desktop_uuid }, { "features", std::to_string(unit.get_features()) } })) {
        return false;
    }
    while (auto request = transport->receive_request()) {
        json::value result = json::object {};
        const bool ok = desktop.dispatch(*transport, *request, result);
        if (!transport->reply(*request, ok, std::move(result))) {
            return stopped && stopped();
        }
    }
    return true;
}
} // namespace maa_provider
