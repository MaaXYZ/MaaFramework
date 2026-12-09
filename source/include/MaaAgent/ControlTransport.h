#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include "MaaAgent/Transceiver.h"

MAA_AGENT_NS_BEGIN

struct ControlRequest
{
    std::string op;
    json::value args;
    int64_t _req_id = 0;
    MessageTypePlaceholder _ControlRequest = 1;
    MEO_JSONIZATION(op, args, _req_id, _ControlRequest);
};

struct ControlResponse
{
    bool ok = false;
    json::value payload;
    int64_t _resp_id = 0;
    MessageTypePlaceholder _ControlResponse = 1;
    MEO_JSONIZATION(ok, MEO_KEY("result") payload, _resp_id, _ControlResponse);
};

// One instance owns one ordered control session. The caller serializes its operations.
class ControlTransport final
    : private Transceiver
    , private zmq::monitor_t
{
public:
    static std::unique_ptr<ControlTransport> open(uint16_t loopback_port);
    bool connected();
    std::optional<ControlResponse> request(const std::string& op, json::value args = json::object {});
    using Transceiver::get_image_cache;

    std::string listen(std::function<bool()> stop);
    std::unique_ptr<ControlTransport> retry_listener();
    void accept_peer();
    std::optional<ControlRequest> receive_request();
    bool reply(const ControlRequest& req, bool ok, json::value result = json::object {});
    using Transceiver::send_image;

private:
    void configure_pair_socket() override;
    bool read_monitor_events();
    bool poll(zmq::pollitem_t& pollitem) override;

    bool handle_inserted_request(const json::value&) override { return false; }

    void on_event_listening(const zmq_event_t& event, const char*) override;
    void on_event_accepted(const zmq_event_t& event, const char*) override;
    void on_event_connected(const zmq_event_t& event, const char*) override;
    void on_event_disconnected(const zmq_event_t& event, const char*) override;

    bool listening_ = false;
    bool disconnected_ = false;
    bool awaiting_handshake_ = false;
    int listening_fd_ = -1;
    int inherited_fd_ = -1;
    std::optional<int32_t> peer_fd_;
    int64_t req_id_ = 0;
    std::chrono::steady_clock::time_point deadline_ = std::chrono::steady_clock::time_point::max();
    std::function<bool()> stop_;
};

MAA_AGENT_NS_END
