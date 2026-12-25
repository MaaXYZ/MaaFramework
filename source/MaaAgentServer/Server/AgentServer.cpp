#include "AgentServer.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <exception>
#include <new>
#include <ranges>
#include <utility>

#include "Global/ProcessState.h"
#include "MaaAgent/Message.hpp"
#include "MaaUtils/Buffer/ImageBuffer.hpp"
#include "MaaUtils/Buffer/StringBuffer.hpp"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/ScopeLeave.hpp"
#include "RemoteInstance/RemoteContext.h"

MAA_AGENT_SERVER_NS_BEGIN

namespace
{
constexpr std::chrono::milliseconds kPollInterval { 100 };
constexpr std::chrono::milliseconds kShutdownSocketLinger { 200 };

thread_local std::chrono::steady_clock::time_point s_poll_deadline = std::chrono::steady_clock::time_point::max();

void abandon_thread(std::thread& thread) noexcept
{
    if (!thread.joinable()) {
        return;
    }

    union RawThread
    {
        std::thread th;

        RawThread() noexcept {}

        ~RawThread() noexcept {}
    };

    RawThread sink;
    ::new (&sink.th) std::thread(std::move(thread));
}
} // namespace

AgentServer::~AgentServer()
{
    if (is_dll_detaching()) {
        // Windows DLL_PROCESS_DETACH 运行在 Loader Lock 之下：
        // 进程退出时其他线程已被系统终止且 Winsock 状态不可靠，FreeLibrary 卸载时也不可在锁内 join 线程或 zmq_ctx_term。
        // 直接放弃线程与通信句柄由系统回收，避免断言、死锁或 std::terminate（MaaFramework#1708）。
        abandon_thread(msg_thread_);
        abandon_socket();
        return;
    }

    bool need_shutdown = false;
    {
        std::unique_lock lock(msg_loop_mutex_);
        need_shutdown = msg_loop_active_ || msg_thread_.joinable();
    }
    if (need_shutdown || zmq_sock_ || zmq_ctx_) {
        shut_down();
    }
}

bool AgentServer::start_up(const std::string& identifier)
{
    LogFunc << VAR(identifier);

    if (identifier.empty()) {
        LogError << "identifier is empty";
        return false;
    }

    {
        std::unique_lock lock(msg_loop_mutex_);
        if (std::this_thread::get_id() == msg_loop_thread_id_) {
            LogError << "start_up called from msg_thread";
            return false;
        }
    }

    std::unique_lock lifecycle_lock(lifecycle_mutex_);

    std::thread previous_thread;
    {
        std::unique_lock lock(msg_loop_mutex_);
        if (msg_loop_active_) {
            LogError << "AgentServer is already running";
            return false;
        }
        if (msg_thread_.joinable()) {
            previous_thread = std::move(msg_thread_);
        }
        msg_thread_detached_ = false;
        deferred_shut_down_ = false;
    }

    if (previous_thread.joinable()) {
        try {
            previous_thread.join();
        }
        catch (const std::exception& e) {
            LogError << "failed to join finished msg_thread" << VAR(e.what());
        }
    }
    uninit_socket(kShutdownSocketLinger);
    if (void* old_pin = std::exchange(pinned_module_, nullptr)) {
        unpin_current_module(old_pin);
    }

    void* module_pin = pin_current_module();
    try {
        auto port_opt = parse_tcp_port(identifier);

        if (port_opt) {
            LogInfo << "Using TCP mode" << VAR(*port_opt);
            init_tcp_socket(*port_opt, false);
        }
        else {
            init_socket(identifier, false);
        }

        std::unique_lock lock(msg_loop_mutex_);
        msg_loop_running_ = true;
        msg_loop_active_ = true;
        try {
            msg_thread_ = std::thread(&AgentServer::request_msg_loop, this);
        }
        catch (...) {
            msg_loop_running_ = false;
            msg_loop_active_ = false;
            throw;
        }
        msg_loop_thread_id_ = msg_thread_.get_id();
        pinned_module_ = module_pin;
    }
    catch (const std::exception& e) {
        LogError << "failed to start AgentServer" << VAR(identifier) << VAR(e.what());
        uninit_socket(std::chrono::milliseconds(0));
        unpin_current_module(module_pin);
        return false;
    }

    return true;
}

void AgentServer::shut_down()
{
    LogFunc << VAR(ipc_addr_);

    {
        std::unique_lock lock(msg_loop_mutex_);
        if (std::this_thread::get_id() == msg_loop_thread_id_) {
            // 在消息线程回调中调用时，延后到当前请求回包完成后由消息循环收尾，避免丢回包或自等死锁。
            deferred_shut_down_ = true;
            s_poll_deadline = std::chrono::steady_clock::now() + kShutdownSocketLinger;
            LogWarn << "shut_down called from msg_thread; deferring teardown";
            return;
        }
    }

    std::unique_lock lifecycle_lock(lifecycle_mutex_);

    msg_loop_running_ = false;

    std::thread thread_to_join;
    bool wait_for_loop = false;
    {
        std::unique_lock lock(msg_loop_mutex_);
        if (msg_thread_.joinable()) {
            thread_to_join = std::move(msg_thread_);
        }
        wait_for_loop = msg_loop_active_;
        msg_thread_detached_ = false;
        deferred_shut_down_ = false;
    }

    if (thread_to_join.joinable()) {
        try {
            thread_to_join.join();
        }
        catch (const std::exception& e) {
            LogError << "failed to join msg_thread" << VAR(e.what());
        }
    }

    if (wait_for_loop) {
        std::unique_lock lock(msg_loop_mutex_);
        msg_loop_cv_.wait(lock, [this]() { return !msg_loop_active_; });
    }

    uninit_socket(kShutdownSocketLinger);

    if (void* module_pin = std::exchange(pinned_module_, nullptr)) {
        unpin_current_module(module_pin);
    }
}

void AgentServer::join()
{
    LogFunc << VAR(ipc_addr_);

    std::thread thread_to_join;
    {
        std::unique_lock lock(msg_loop_mutex_);
        if (std::this_thread::get_id() == msg_loop_thread_id_) {
            LogError << "join called from msg_thread";
            return;
        }
        if (msg_thread_detached_ || !msg_thread_.joinable()) {
            LogError << "msg_thread is not joinable";
            return;
        }
        thread_to_join = std::move(msg_thread_);
    }

    try {
        thread_to_join.join();
    }
    catch (const std::exception& e) {
        LogError << "failed to join msg_thread" << VAR(e.what());
    }
}

void AgentServer::detach()
{
    LogFunc << VAR(ipc_addr_);

    std::unique_lock lock(msg_loop_mutex_);
    if (msg_thread_detached_ || !msg_thread_.joinable()) {
        LogError << "msg_thread is not joinable";
        return;
    }

    // 逻辑分离：保留底层线程句柄，使后续 shut_down() 仍可真正等待线程退出后再允许卸载 DLL。
    msg_thread_detached_ = true;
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

    if (handle_image_header(j)) {
        return true;
    }
    else if (handle_image_encoded_header(j)) {
        return true;
    }
    else if (handle_recognition_request(j)) {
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

    MaaRect out_box {};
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

    return send(msg);
}

bool AgentServer::handle_shut_down_request(const json::value& j)
{
    if (!j.is<ShutDownRequest>()) {
        return false;
    }

    LogInfo << VAR(ipc_addr_);

    OnScopeLeave([this]() {
        s_poll_deadline = std::chrono::steady_clock::time_point::max();
        msg_loop_running_ = false;
    });

    // 为关闭回包设置有限等待，避免对端停止接收且发送队列已满时无限阻塞。
    s_poll_deadline = std::chrono::steady_clock::now() + kShutdownSocketLinger;
    send(ShutDownResponse {});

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

    send(ContextEventResponse {});

    return true;
}

bool AgentServer::poll(zmq::pollitem_t& pollitem)
{
    using Clock = std::chrono::steady_clock;

    while (msg_loop_running_) {
        auto interval = kPollInterval;
        if (s_poll_deadline != Clock::time_point::max()) {
            const auto now = Clock::now();
            if (now >= s_poll_deadline) {
                return false;
            }
            interval = std::min(interval, std::chrono::ceil<std::chrono::milliseconds>(s_poll_deadline - now));
        }

        const int count = zmq_poll(&pollitem, 1, static_cast<long>(interval.count()));
        if (count < 0) {
            const int error = zmq_errno();
            if (error == EINTR) {
                continue;
            }
            LogError << "failed to poll socket" << zmq_strerror(error) << VAR(ipc_addr_);
            return false;
        }
        if (count > 0 && (pollitem.revents & pollitem.events)) {
            return true;
        }
    }
    return false;
}

void AgentServer::request_msg_loop()
{
    LogFunc << VAR(ipc_addr_);

    OnScopeLeave([this]() {
        s_poll_deadline = std::chrono::steady_clock::time_point::max();
        std::unique_lock lock(msg_loop_mutex_);
        msg_loop_active_ = false;
        msg_loop_thread_id_ = {};
        msg_loop_cv_.notify_all();
    });

    bool teardown_on_exit = false;
    while (msg_loop_running_) {
        auto msg_opt = recv(/* log_poll_failure = */ false);
        if (!msg_opt) {
            if (msg_loop_running_) {
                LogError << "failed to recv msg" << VAR(ipc_addr_);
            }
            break;
        }
        const json::value& j = *msg_opt;
        dispatch_inserted_request(j);
        if (deferred_shut_down_.exchange(false)) {
            s_poll_deadline = std::chrono::steady_clock::time_point::max();
            msg_loop_running_ = false;
            teardown_on_exit = true;
            break;
        }
    }

    if (teardown_on_exit) {
        uninit_socket(kShutdownSocketLinger);
    }
}

MAA_AGENT_SERVER_NS_END
