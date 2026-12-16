#pragma once

#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

#include <meojson/json.hpp>
#include <zmq.hpp>

#include "Common/MaaTypes.h"
#include "MaaUtils/Logger.h"
#include "Message.hpp"

#ifdef _WIN32
#include "MaaAgent/IpcSocketFile.hpp"
#endif

#include "Common/Conf.h"

MAA_AGENT_NS_BEGIN

class Transceiver
{
    using ImageEncodedBuffer = std::vector<uint8_t>;

public:
    virtual ~Transceiver();

public:
    template <typename ResponseT, typename RequestT>
    std::optional<ResponseT> send_and_recv(const RequestT& req)
    {
        std::optional<json::value> resp_opt = send_and_recv_impl(req, [](const json::value& j) { return j.is<ResponseT>(); });
        if (!resp_opt) {
            return std::nullopt;
        }
        if (!resp_opt->is<ResponseT>()) {
            LogError << "response type mismatch" << VAR(*resp_opt);
            return std::nullopt;
        }
        return resp_opt->as<ResponseT>();
    }

    std::string send_image(const cv::Mat& mat);
    std::string send_image_encoded(const ImageEncodedBuffer& encoded_data);
    cv::Mat get_image_cache(const std::string& uuid);
    ImageEncodedBuffer get_image_encoded_cache(const std::string& uuid);

protected:
    enum class Protocol
    {
        Agent,
        Controller,
    };

    explicit Transceiver(Protocol protocol = Protocol::Agent)
        : protocol_(protocol)
    {
    }

    virtual bool handle_inserted_request(const json::value& j) = 0;

    virtual void configure_pair_socket() { }

    virtual bool poll(zmq::pollitem_t& pollitem);

    bool dispatch_inserted_request(const json::value& j);
    bool handle_image(const ImageHeader& header);

    void init_socket(const std::string& identifier, bool bind);
    void reset_socket(std::chrono::milliseconds linger = std::chrono::milliseconds(0));

    bool send(const json::value& j);
    bool send_no_wait(const json::value& j);
    std::optional<json::value> recv(bool log_poll_failure = true);

    bool alive();
    void set_timeout(const std::chrono::milliseconds& timeout);

private:
    void create_pair_socket();
    void bind_socket();
    void close_socket(std::chrono::milliseconds linger);
    void abort_socket();
    bool send_impl(const json::value& j);
    bool send_image_frames(const json::value& header, const void* data, size_t size);
    bool recv_image_payload(zmq::message_t& payload);
    bool handle_image_encoded(const ImageEncodedHeader& header);

    // is_untagged_response 只用于认领不带 _resp_id 的回包（老版本对端）
    std::optional<json::value> send_and_recv_impl(json::value req, bool (*is_untagged_response)(const json::value&));
    static bool is_response(const json::value& j);
    std::optional<json::value> take_pending_response(int64_t req_id);
    void stash_response(int64_t resp_id, json::value msg);

protected:
    // 返回实际绑定的端口号，如果传入 0 则自动选择可用端口
    uint16_t init_tcp_socket(uint16_t port, bool bind);

    // 纯数字 identifier 视为 TCP 端口号，范围限制为 1-65535
    static std::optional<uint16_t> parse_tcp_port(const std::string& identifier);

    // 检测 IPC 是否可能失败（Windows 下的路径问题等）
    static bool should_fallback_to_tcp();

protected:
    static constexpr std::chrono::milliseconds kShutdownSocketLinger { 200 };

    zmq::context_t zmq_ctx_;
    zmq::socket_t zmq_sock_;
    std::atomic<std::chrono::steady_clock::time_point> shutdown_deadline_ { std::chrono::steady_clock::time_point::max() };

    std::string ipc_addr_;
    std::filesystem::path ipc_path_;
    bool is_tcp_ = false;
    uint16_t tcp_port_ = 0;

    std::map<std::string /* uuid */, cv::Mat> recved_images_;
    std::map<std::string /* uuid */, ImageEncodedBuffer> recved_images_encoded_;

private:
    static constexpr const char* kReqIdKey = "_req_id";
    static constexpr const char* kRespIdKey = "_resp_id";

    inline static std::atomic<int64_t> s_req_id_ = 0;

    // 本线程正在处理的对端请求（嵌套时压栈），栈顶所属实例发出的回包带上其编号
    struct HandlingRequest
    {
        const Transceiver* owner = nullptr;
        std::optional<int64_t> req_id;
    };

    inline static thread_local std::vector<HandlingRequest> s_handling_requests_;

    // key 仅在该请求等待期间存在，迟到的回包据此丢弃，表大小受限于同时在等的请求数；
    // value 是嵌套等待时被内层循环收到、留给外层取的回包
    std::mutex pending_mutex_;
    std::map<int64_t, std::optional<json::value>> pending_responses_;

    const Protocol protocol_;
    bool is_bound_ = false;
#ifdef _WIN32
    IpcSocketFile ipc_file_;
#endif

    std::mutex socket_mutex_;
    zmq::pollitem_t zmq_pollitem_send_ { };
    zmq::pollitem_t zmq_pollitem_recv_ { };
    std::atomic<std::chrono::milliseconds> timeout_ { std::chrono::milliseconds::max() };
};

MAA_AGENT_NS_END
