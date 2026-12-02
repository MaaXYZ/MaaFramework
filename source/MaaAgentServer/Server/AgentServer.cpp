#include "AgentServer.h"

#include <ranges>

#include "MaaAgent/Message.hpp"
#include "MaaUtils/Buffer/ImageBuffer.hpp"
#include "MaaUtils/Buffer/StringBuffer.hpp"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/Logger.h"
#include "RemoteInstance/RemoteContext.h"

MAA_AGENT_SERVER_NS_BEGIN

AgentServer::AgentServer()
{
    // Transceiver logs during static destruction, so the logger must outlive this singleton.
    MAA_LOG_NS::Logger::get_instance();
}

bool AgentServer::start_up(const std::string& identifier)
{
    LogFunc << VAR(identifier);

    if (identifier.empty()) {
        LogError << "identifier is empty";
        return false;
    }

    std::scoped_lock state_lock(state_mutex_);
    if (!msg_loop_finished_) {
        return false;
    }
    std::scoped_lock thread_lock(thread_mutex_);
    if (msg_thread_.joinable()) {
        return false;
    }
    watch_peer_events(custom_controllers_.empty() ? 0 : ZMQ_EVENT_DISCONNECTED);
    try {
        // A previous joined session may already have closed its ZeroMQ context.
        if (zmq_sock_.handle() || !zmq_ctx_.handle()) {
            uninit_socket();
            zmq_ctx_ = zmq::context_t();
        }
        if (auto port = parse_tcp_port(identifier)) {
            init_tcp_socket(*port, false);
        }
        else {
            init_socket(identifier, false);
        }
        msg_loop_running_ = true;
        msg_loop_finished_ = false;
        msg_thread_ = std::thread(&AgentServer::request_msg_loop, this);
    }
    catch (const std::exception& e) {
        LogError << "failed to start Agent server" << e.what();
        msg_loop_running_ = false;
        msg_loop_finished_ = true;
        msg_loop_finished_.notify_all();
        return false;
    }
    return true;
}

void AgentServer::shut_down()
{
    LogFunc << VAR(ipc_addr_);
    {
        std::scoped_lock lock(state_mutex_);
        if (msg_loop_running_.exchange(false)) {
            zmq_ctx_.shutdown();
        }
    }
    // A callback cannot wait for its own thread to exit. An external join still
    // waits for both the main loop and the controller service to finish.
    if (is_agent_server_thread) {
        return;
    }
    join();
    std::scoped_lock lock(state_mutex_);
    if (msg_loop_finished_) {
        uninit_socket();
    }
}

void AgentServer::join()
{
    LogFunc << VAR(ipc_addr_);

    if (is_agent_server_thread) {
        return;
    }
    std::scoped_lock lock(thread_mutex_);
    if (msg_thread_.joinable()) {
        msg_thread_.join();
    }
    else {
        msg_loop_finished_.wait(false);
    }
}

void AgentServer::detach()
{
    LogFunc << VAR(ipc_addr_);
    std::scoped_lock lock(thread_mutex_);
    if (msg_thread_.joinable()) {
        msg_thread_.detach();
    }
}

bool AgentServer::register_custom_recognition(const std::string& name, MaaCustomRecognitionCallback recognition, void* trans_arg)
{
    LogInfo << VAR(name) << VAR_VOIDP(recognition) << VAR_VOIDP(trans_arg);

    if (name.empty() || recognition == nullptr) {
        LogError << "name or recognition is null";
        return false;
    }

    if (custom_recognitions_.contains(name) || custom_actions_.contains(name)) {
        LogError << "custom name already registered" << VAR(name);
        return false;
    }

    return custom_recognitions_.emplace(name, CustomRecognitionSession { recognition, trans_arg }).second;
}

bool AgentServer::register_custom_action(const std::string& name, MaaCustomActionCallback action, void* trans_arg)
{
    LogInfo << VAR(name) << VAR_VOIDP(action) << VAR_VOIDP(trans_arg);

    if (name.empty() || action == nullptr) {
        LogError << "name or action is null";
        return false;
    }

    if (custom_recognitions_.contains(name) || custom_actions_.contains(name)) {
        LogError << "custom name already registered" << VAR(name);
        return false;
    }

    return custom_actions_.emplace(name, CustomActionSession { action, trans_arg }).second;
}

bool AgentServer::register_custom_controller(const std::string& name, const MaaCustomControllerCallbacks& callbacks, void* arg)
{
    std::scoped_lock lock(state_mutex_);
    if (!msg_loop_finished_) {
        LogError << "Register controllers before Agent startup";
        return false;
    }
    return custom_controllers_.emplace(name, ControllerRegistration { callbacks, arg }).second;
}

MaaSinkId AgentServer::add_resource_sink(MaaEventCallback sink, void* trans_arg)
{
    return res_notifier_.add_sink(sink, trans_arg);
}

MaaSinkId AgentServer::add_controller_sink(MaaEventCallback sink, void* trans_arg)
{
    return ctrl_notifier_.add_sink(sink, trans_arg);
}

MaaSinkId AgentServer::add_tasker_sink(MaaEventCallback sink, void* trans_arg)
{
    return tasker_notifier_.add_sink(sink, trans_arg);
}

MaaSinkId AgentServer::add_context_sink(MaaEventCallback sink, void* trans_arg)
{
    return ctx_notifier_.add_sink(sink, trans_arg);
}

bool AgentServer::handle_inserted_request(const json::value& j)
{
    // LogInfo << VAR(j) << VAR(ipc_addr_);

    if (j.is<CustomControllerRequest>()) {
        const auto req = j.as<CustomControllerRequest>();
        return send(controller_service_ ? controller_service_->invoke_nested_getter(req) : CustomControllerResponse {});
    }
    if (handle_recognition_request(j)) {
        return true;
    }
    else if (handle_action_request(j)) {
        return true;
    }
    else if (handle_resource_event(j)) {
        return true;
    }
    else if (handle_controller_event(j)) {
        return true;
    }
    else if (handle_tasker_event(j)) {
        return true;
    }
    else if (handle_context_event(j)) {
        return true;
    }
    else if (handle_start_up_request(j)) {
        return true;
    }
    else if (handle_shut_down_request(j)) {
        return true;
    }
    else {
        LogError << "unexpected msg" << VAR(j);
        return false;
    }
}

bool AgentServer::handle_recognition_request(const json::value& j)
{
    if (!j.is<CustomRecognitionRequest>()) {
        return false;
    }

    const CustomRecognitionRequest& req = j.as<CustomRecognitionRequest>();
    LogInfo << VAR(req) << VAR(ipc_addr_);

    auto it = custom_recognitions_.find(req.custom_recognition_name);
    if (it == custom_recognitions_.end()) {
        LogError << "custom_recognition not found" << VAR(req);
        return true;
    }

    const CustomRecognitionSession& session = it->second;
    if (!session.recognition) {
        LogError << "recognition is null" << VAR(req);
        return true;
    }

    RemoteContext context(*this, req.context_id);
    cv::Mat mat = get_image_cache(req.image);
    ImageBuffer mat_buffer(mat);
    MaaRect rect { req.roi[0], req.roi[1], req.roi[2], req.roi[3] };

    MaaRect out_box { };
    StringBuffer out_detail;

    MaaBool ret = session.recognition(
        &context,
        req.task_id,
        req.node_name.c_str(),
        req.custom_recognition_name.c_str(),
        req.custom_recognition_param.c_str(),
        &mat_buffer,
        &rect,
        session.trans_arg,
        &out_box,
        &out_detail);

    CustomRecognitionResponse resp {
        .ret = static_cast<bool>(ret),
        .out_box = { out_box.x, out_box.y, out_box.width, out_box.height },
        .out_detail = out_detail.get(),
    };
    LogInfo << VAR(resp) << VAR(ipc_addr_);

    send(resp);

    return true;
}

bool AgentServer::handle_action_request(const json::value& j)
{
    if (!j.is<CustomActionRequest>()) {
        return false;
    }

    const CustomActionRequest& req = j.as<CustomActionRequest>();
    LogInfo << VAR(req) << VAR(ipc_addr_);

    auto it = custom_actions_.find(req.custom_action_name);
    if (it == custom_actions_.end()) {
        LogError << "custom_action not found" << VAR(req);
        return true;
    }

    const CustomActionSession& session = it->second;
    if (!session.action) {
        LogError << "action is null" << VAR(req);
        return true;
    }

    RemoteContext context(*this, req.context_id);
    MaaRect rect { req.box[0], req.box[1], req.box[2], req.box[3] };

    MaaBool ret = session.action(
        &context,
        req.task_id,
        req.node_name.c_str(),
        req.custom_action_name.c_str(),
        req.custom_action_param.c_str(),
        req.reco_id,
        &rect,
        session.trans_arg);

    CustomActionResponse resp {
        .ret = static_cast<bool>(ret),
    };
    LogInfo << VAR(resp) << VAR(ipc_addr_);

    send(resp);

    return true;
}

bool AgentServer::handle_start_up_request(const json::value& j)
{
    if (!j.is<StartUpRequest>()) {
        return false;
    }

    const StartUpRequest& req = j.as<StartUpRequest>();
    LogInfo << VAR(req) << VAR(ipc_addr_);

    if (req.protocol != kProtocolVersion) {
        LogError << "Protocol version mismatch" << "client:" << VAR(req.version) << VAR(req.protocol) << "server:" << VAR(MAA_VERSION)
                 << VAR(kProtocolVersion) << VAR(ipc_addr_);
        LogError << "Please update" << (req.protocol < kProtocolVersion ? "AgentClient" : "AgentServer");
    }

    auto action_names = custom_actions_ | std::views::keys;
    auto reco_names = custom_recognitions_ | std::views::keys;

    StartUpResponse msg {
        .actions = { action_names.begin(), action_names.end() },
        .recognitions = { reco_names.begin(), reco_names.end() },
    };

    if (req.protocol == kProtocolVersion && req.supports_typed_controllers && !custom_controllers_.empty()) {
        controller_service_ = std::make_unique<ControllerService>(custom_controllers_);
        try {
            msg.controller_endpoint = controller_service_->start(is_tcp_);
        }
        catch (const std::exception& e) {
            // Empty endpoint and nonempty names make startup fail on the client.
            LogError << "failed to start controller service" << e.what();
            controller_service_.reset();
        }
        for (const auto& [name, registration] : custom_controllers_) {
            msg.controllers.push_back(name);
        }
    }
    return send(msg);
}

bool AgentServer::handle_shut_down_request(const json::value& j)
{
    if (!j.is<ShutDownRequest>()) {
        return false;
    }

    LogInfo << VAR(ipc_addr_);

    msg_loop_running_ = false;

    send(ShutDownResponse { });

    return true;
}

bool AgentServer::handle_resource_event(const json::value& j)
{
    if (!j.is<ResourceEventRequest>()) {
        return false;
    }

    const ResourceEventRequest& req = j.as<ResourceEventRequest>();
    // LogFunc << VAR(req) << VAR(ipc_addr_) << VAR(req.message);

    RemoteResource resource(*this, req.resource_id);
    res_notifier_.notify(&resource, req.message, req.details);

    // FIXME: Client 对 Resource/Controller/Tasker 事件是单向 send、不等回包；这里若继续 ACK，
    // EventResponse 会堆在 Client 收件箱，打满 ZMQ 后两端互相阻塞，表现为 Agent IPC 死锁（MaaEnd#5623）。
    // send(ResourceEventResponse { });

    return true;
}

bool AgentServer::handle_controller_event(const json::value& j)
{
    if (!j.is<ControllerEventRequest>()) {
        return false;
    }
    const ControllerEventRequest& req = j.as<ControllerEventRequest>();
    // LogFunc << VAR(req) << VAR(ipc_addr_) << VAR(req.message);

    RemoteController controller(*this, req.controller_id);
    ctrl_notifier_.notify(&controller, req.message, req.details);

    // FIXME: 见 handle_resource_event
    // send(ControllerEventResponse { });

    return true;
}

bool AgentServer::handle_tasker_event(const json::value& j)
{
    if (!j.is<TaskerEventRequest>()) {
        return false;
    }
    const TaskerEventRequest& req = j.as<TaskerEventRequest>();
    // LogFunc << VAR(req) << VAR(ipc_addr_) << VAR(req.message);

    RemoteTasker tasker(*this, req.tasker_id);
    tasker_notifier_.notify(&tasker, req.message, req.details);

    // FIXME: 见 handle_resource_event
    // send(TaskerEventResponse { });

    return true;
}

bool AgentServer::handle_context_event(const json::value& j)
{
    if (!j.is<ContextEventRequest>()) {
        return false;
    }
    const ContextEventRequest& req = j.as<ContextEventRequest>();
    // LogFunc << VAR(req) << VAR(ipc_addr_) << VAR(req.message);

    RemoteContext context(*this, req.context_id);
    ctx_notifier_.notify(&context, req.message, req.details);

    send(ContextEventResponse { });

    return true;
}

void AgentServer::request_msg_loop()
{
    LogFunc << VAR(ipc_addr_);

    is_agent_server_thread = true;
    try {
        while (msg_loop_running_) {
            auto msg_opt = recv();
            if (!msg_opt) {
                break;
            }
            dispatch_inserted_request(*msg_opt);
        }
    }
    catch (const zmq::error_t& e) {
        if (e.num() != ETERM) {
            LogError << "agent server socket error" << e.what();
        }
    }
    controller_service_.reset();
    std::scoped_lock lock(state_mutex_);
    custom_controllers_.clear();
    msg_loop_running_ = false;
    msg_loop_finished_ = true;
    msg_loop_finished_.notify_all();
}

MAA_AGENT_SERVER_NS_END
