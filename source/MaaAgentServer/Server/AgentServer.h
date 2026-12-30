#pragma once

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <meojson/json.hpp>
#include <zmq.hpp>

#include "Common/Conf.h"
#include "MaaAgent/Transceiver.h"
#include "MaaAgentServer/MaaAgentServerDef.h"
#include "MaaUtils/SingletonHolder.hpp"
#include "Utils/EventDispatcher.hpp"

MAA_AGENT_SERVER_NS_BEGIN

class AgentServer
    : public SingletonHolder<AgentServer>
    , public Transceiver
{
    struct CustomRecognitionSession
    {
        MaaCustomRecognitionCallback recognition = nullptr;
        void* trans_arg = nullptr;
    };

    struct CustomActionSession
    {
        MaaCustomActionCallback action = nullptr;
        void* trans_arg = nullptr;
    };

public:
    ~AgentServer() = default;

    bool start_up(const std::string& identifier);
    void shut_down();
    void join();
    void detach();

    bool register_custom_recognition(const std::string& name, MaaCustomRecognitionCallback recognition, void* trans_arg);
    bool register_custom_action(const std::string& name, MaaCustomActionCallback action, void* trans_arg);

    MaaSinkId add_resource_sink(MaaEventCallback sink, void* trans_arg);
    MaaSinkId add_controller_sink(MaaEventCallback sink, void* trans_arg);
    MaaSinkId add_tasker_sink(MaaEventCallback sink, void* trans_arg);
    MaaSinkId add_context_sink(MaaEventCallback sink, void* trans_arg);

public:
    virtual bool handle_inserted_request(const json::value& j) override;

private:
    bool handle_recognition_request(const json::value& j);
    bool handle_action_request(const json::value& j);
    bool handle_start_up_request(const json::value& j);
    bool handle_shut_down_request(const json::value& j);

    bool handle_resource_event(const json::value& j);
    bool handle_controller_event(const json::value& j);
    bool handle_tasker_event(const json::value& j);
    bool handle_context_event(const json::value& j);

    void request_msg_loop();
    bool should_stop_waiting() const override;

private:
    std::unordered_map<std::string, CustomRecognitionSession> custom_recognitions_;
    std::unordered_map<std::string, CustomActionSession> custom_actions_;

    EventDispatcher res_notifier_;
    EventDispatcher ctrl_notifier_ = EventDispatcher(false);
    EventDispatcher tasker_notifier_;
    EventDispatcher ctx_notifier_;

    // 本地停止标志：消息线程在 poll 等待中读取，宿主线程在 ShutDown 时写入
    // Local stop flag written by the host thread in ShutDown and read by the message thread while polling
    std::atomic<bool> msg_loop_running_ = false;
    std::thread msg_thread_;
    // 串行化 join/detach 的检查与执行，避免多线程同时操作同一线程对象
    // Serialize the joinable check and join/detach call so concurrent callers cannot operate on the same thread twice
    std::mutex msg_thread_mutex_;
    // 记录消息循环是否真正退出，供已 detach 的线程在关闭前等待
    // Tracks whether the message loop has exited so shut_down can wait even after detach
    std::mutex msg_loop_state_mutex_;
    std::condition_variable msg_loop_done_cv_;
    bool msg_loop_exited_ = true;
    std::thread::id msg_thread_id_;
};

MAA_AGENT_SERVER_NS_END
