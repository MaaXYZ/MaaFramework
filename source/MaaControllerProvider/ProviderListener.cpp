#include "ProviderListener.h"

#include <limits>

#include "MaaUtils/SafeWindows.hpp"

namespace maa_provider
{
using namespace std::chrono_literals;
using MAA_AGENT_NS::ControlRequest;
using MAA_AGENT_NS::ControlResponse;

ProviderListener::ProviderListener(std::function<bool()> stop)
{
    listening_ = true;
    stop_ = std::move(stop);
}

ProviderListener::~ProviderListener()
{
    if (inherited_fd_ >= 0) {
        closesocket(static_cast<SOCKET>(inherited_fd_));
    }
}

void ProviderListener::configure_pair_socket()
{
    if (inherited_fd_ >= 0) {
        zmq_sock_.set(zmq::sockopt::use_fd, inherited_fd_);
    }
    configure_socket_monitor(ZMQ_EVENT_LISTENING | ZMQ_EVENT_ACCEPTED | ZMQ_EVENT_DISCONNECTED);
}

std::string ProviderListener::listen()
{
    try {
        const auto port = init_tcp_socket(0, true);
        inherited_fd_ = -1; // ZeroMQ owns the listening socket after bind succeeds.
        return port ? ipc_addr_ : std::string { };
    }
    catch (const zmq::error_t& e) {
        LogError << "Failed to bind IPC controller endpoint" << e.what();
        return { };
    }
}

int ProviderListener::duplicate_listening_socket() const
{
    WSAPROTOCOL_INFOW info { };
    if (WSADuplicateSocketW(static_cast<SOCKET>(listening_fd_), GetCurrentProcessId(), &info) != 0) {
        return -1;
    }
    const auto copy =
        WSASocketW(FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, FROM_PROTOCOL_INFO, &info, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
    if (copy == INVALID_SOCKET) {
        return -1;
    }
    if (copy > static_cast<SOCKET>(std::numeric_limits<int>::max())) {
        closesocket(copy);
        return -1;
    }
    return static_cast<int>(copy);
}

std::unique_ptr<ProviderListener>
    ProviderListener::reject_peer(std::unique_ptr<ProviderListener> listener, const std::optional<ControlRequest>& request)
{
    if (!listener->read_monitor_events() || listener->listening_fd_ < 0 || (listener->stop_ && listener->stop_())) {
        return nullptr;
    }
    auto next = std::make_unique<ProviderListener>(listener->stop_);
    next->inherited_fd_ = listener->duplicate_listening_socket();
    if (next->inherited_fd_ < 0) {
        return nullptr;
    }
    if (request) {
        listener->reply(*request, false);
    }
    // Keep the port and its accept backlog, but let only one PAIR socket accept connections at a time.
    const auto endpoint = listener->ipc_addr_;
    listener.reset();
    if (next->listen() != endpoint) {
        return nullptr;
    }
    return next;
}

void ProviderListener::accept_peer()
{
    awaiting_handshake_ = false;
    deadline_ = std::chrono::steady_clock::time_point::max();
}

void ProviderListener::on_event_listening(const zmq_event_t& event, const char*)
{
    listening_fd_ = event.value;
}

void ProviderListener::on_event_accepted(const zmq_event_t& event, const char*)
{
    if (peer_fd_) {
        return;
    }
    peer_fd_ = event.value;
    if (awaiting_handshake_) {
        deadline_ = std::chrono::steady_clock::now() + 5s;
    }
}

std::optional<ControlRequest> ProviderListener::receive_request()
{
    // A closed controller or launcher ends the Provider's request loop normally.
    auto msg = recv(/* log_poll_failure = */ false);
    if (!msg || !msg->is<ControlRequest>()) {
        return std::nullopt;
    }
    auto req = msg->as<ControlRequest>();
    if (req._ControlRequest != 1 || !req.args.is_object()) {
        return std::nullopt;
    }
    return req;
}

bool ProviderListener::reply(const ControlRequest& req, bool ok, json::value result)
{
    return send(ControlResponse { .ok = ok, .payload = std::move(result), ._resp_id = req._req_id });
}

} // namespace maa_provider
