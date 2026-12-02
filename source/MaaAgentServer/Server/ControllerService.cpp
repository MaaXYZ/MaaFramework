#include "ControllerService.h"

#include "MaaUtils/Buffer/ImageBuffer.hpp"
#include "MaaUtils/Buffer/StringBuffer.hpp"
#include "MaaUtils/Uuid.h"

MAA_AGENT_SERVER_NS_BEGIN

ControllerService::ControllerService(std::map<std::string, ControllerRegistration> registrations)
    : registrations_(std::move(registrations))
{
}

ControllerService::~ControllerService()
{
    if (thread_.joinable()) {
        zmq_ctx_.shutdown();
        thread_.join();
    }
}

std::string ControllerService::start(bool tcp)
{
    std::string endpoint;
    if (tcp) {
        endpoint = std::to_string(init_tcp_socket(0, true));
    }
    else {
        endpoint = make_uuid();
        init_socket(endpoint, true);
    }
    thread_ = std::thread(&ControllerService::run, this);
    return endpoint;
}

void ControllerService::run()
{
    is_agent_server_thread = true;
    try {
        while (auto msg = recv()) {
            dispatch_inserted_request(*msg);
        }
    }
    catch (const zmq::error_t& e) {
        if (e.num() != ETERM) {
            LogError << "controller channel error" << e.what();
        }
    }
}

CustomControllerResponse ControllerService::invoke_nested_getter(const CustomControllerRequest& req)
{
    auto it = registrations_.find(req.name);
    if (!req.is_getter() || it == registrations_.end()) {
        return {};
    }
    if (it->second.registering_thread != std::this_thread::get_id()) {
        return { .use_device_channel = true };
    }
    return invoke(it->second, req);
}

bool ControllerService::handle_inserted_request(const json::value& j)
{
    CustomControllerResponse resp;
    if (j.is<CustomControllerRequest>()) {
        const auto req = j.as<CustomControllerRequest>();
        auto it = registrations_.find(req.name);
        if (it != registrations_.end()) {
            resp = invoke(it->second, req);
        }
    }
    return send(resp);
}

CustomControllerResponse ControllerService::invoke(const ControllerRegistration& registration, const CustomControllerRequest& req)
{
    const auto& cb = registration.callbacks;
    auto* arg = registration.arg;
    using Request = CustomControllerRequest;
    CustomControllerResponse resp;
    if (const auto* command = std::get_if<Request::Command>(&req.operation)) {
        switch (*command) {
        case Request::Command::Connect:
            resp.success = cb.connect && cb.connect(arg);
            break;
        case Request::Command::Connected:
            resp.success = !cb.connected || cb.connected(arg);
            break;
        case Request::Command::RequestUuid:
        case Request::Command::GetInfo: {
            auto callback = *command == Request::Command::RequestUuid ? cb.request_uuid : cb.get_info;
            StringBuffer buffer;
            if (callback && callback(arg, &buffer)) {
                resp.success = true;
                resp.text = buffer.get();
            }
            break;
        }
        case Request::Command::GetFeatures:
            resp.features = cb.get_features ? cb.get_features(arg) : MaaControllerFeature_None;
            resp.success = true;
            break;
        case Request::Command::Screencap: {
            ImageBuffer image;
            if (cb.screencap && cb.screencap(arg, &image)) {
                resp.image = send_image(image.get());
                resp.success = !resp.image.empty();
            }
            break;
        }
        case Request::Command::Inactive:
            resp.success = !cb.inactive || cb.inactive(arg);
            break;
        }
    }
    else if (const auto* start_app = std::get_if<Request::StartApp>(&req.operation)) {
        resp.success = cb.start_app && cb.start_app(start_app->intent.c_str(), arg);
    }
    else if (const auto* stop_app = std::get_if<Request::StopApp>(&req.operation)) {
        resp.success = cb.stop_app && cb.stop_app(stop_app->intent.c_str(), arg);
    }
    else if (const auto* click = std::get_if<Request::Click>(&req.operation)) {
        resp.success = cb.click && cb.click(click->x, click->y, arg);
    }
    else if (const auto* swipe = std::get_if<Request::Swipe>(&req.operation)) {
        resp.success = cb.swipe && cb.swipe(swipe->x1, swipe->y1, swipe->x2, swipe->y2, swipe->duration, arg);
    }
    else if (const auto* touch_down = std::get_if<Request::TouchDown>(&req.operation)) {
        resp.success = cb.touch_down && cb.touch_down(touch_down->contact, touch_down->x, touch_down->y, touch_down->pressure, arg);
    }
    else if (const auto* touch_move = std::get_if<Request::TouchMove>(&req.operation)) {
        resp.success = cb.touch_move && cb.touch_move(touch_move->contact, touch_move->x, touch_move->y, touch_move->pressure, arg);
    }
    else if (const auto* touch_up = std::get_if<Request::TouchUp>(&req.operation)) {
        resp.success = cb.touch_up && cb.touch_up(touch_up->contact, arg);
    }
    else if (const auto* click_key = std::get_if<Request::ClickKey>(&req.operation)) {
        resp.success = cb.click_key && cb.click_key(click_key->keycode, arg);
    }
    else if (const auto* input_text = std::get_if<Request::InputText>(&req.operation)) {
        resp.success = cb.input_text && cb.input_text(input_text->text.c_str(), arg);
    }
    else if (const auto* key_down = std::get_if<Request::KeyDown>(&req.operation)) {
        resp.success = cb.key_down && cb.key_down(key_down->keycode, arg);
    }
    else if (const auto* key_up = std::get_if<Request::KeyUp>(&req.operation)) {
        resp.success = cb.key_up && cb.key_up(key_up->keycode, arg);
    }
    else if (const auto* scroll = std::get_if<Request::Scroll>(&req.operation)) {
        resp.success = cb.scroll && cb.scroll(scroll->dx, scroll->dy, arg);
    }
    else if (const auto* relative_move = std::get_if<Request::RelativeMove>(&req.operation)) {
        resp.success = cb.relative_move && cb.relative_move(relative_move->dx, relative_move->dy, arg);
    }
    else if (const auto* shell = std::get_if<Request::Shell>(&req.operation)) {
        StringBuffer buffer;
        if (cb.shell && cb.shell(shell->cmd.c_str(), shell->timeout, arg, &buffer)) {
            resp.success = true;
            resp.text = buffer.get();
        }
    }
    return resp;
}

MAA_AGENT_SERVER_NS_END
