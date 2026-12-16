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
class ControlTransport
    : protected Transceiver
    , private zmq::monitor_t
{
public:
    ControlTransport()
        : Transceiver(Protocol::Controller)
    {
    }

    static std::unique_ptr<ControlTransport> open(uint16_t loopback_port);
    bool connected();
    std::optional<ControlResponse> request(const std::string& op, json::value args = json::object { });
    using Transceiver::get_image_cache;

protected:
    void configure_socket_monitor(int events);
    bool read_monitor_events();
    bool listening_ = false;
    std::optional<int32_t> peer_fd_;
    std::chrono::steady_clock::time_point deadline_ = std::chrono::steady_clock::time_point::max();
    std::function<bool()> stop_;

private:
    void configure_pair_socket() override;
    bool poll(zmq::pollitem_t& pollitem) override;

    bool handle_inserted_request(const json::value&) override { return false; }

    void on_event_connected(const zmq_event_t& event, const char*) override;
    void on_event_disconnected(const zmq_event_t& event, const char*) override;

    bool disconnected_ = false;
    int64_t req_id_ = 0;
};

MAA_AGENT_NS_END
