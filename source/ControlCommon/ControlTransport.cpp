#include "MaaAgent/ControlTransport.h"

#include <algorithm>
#include <cerrno>

MAA_AGENT_NS_BEGIN

using namespace std::chrono_literals;

namespace
{
constexpr auto kConnectTimeout = 5s;
constexpr auto kOperationTimeout = 30s;
constexpr auto kPollInterval = 100ms;
} // namespace

void ControlTransport::configure_pair_socket()
{
    configure_socket_monitor(ZMQ_EVENT_CONNECTED | ZMQ_EVENT_DISCONNECTED);
}

void ControlTransport::configure_socket_monitor(int events)
{
    // Never queue commands for a later connection. Dropping an uncertain reply must not replay an input.
    zmq_sock_.set(zmq::sockopt::immediate, 1);
    zmq_sock_.set(zmq::sockopt::reconnect_ivl, -1);
    zmq_sock_.set(zmq::sockopt::linger, 0);
    // Each transport has its own ZeroMQ context, so this inproc address is private to the socket.
    init(zmq_sock_, "inproc://maa-control-monitor", events);
}

std::unique_ptr<ControlTransport> ControlTransport::open(uint16_t loopback_port)
{
    if (loopback_port == 0) {
        return nullptr;
    }
    try {
        auto transport = std::make_unique<ControlTransport>();
        if (!transport->init_tcp_socket(loopback_port, false)) {
            return nullptr;
        }
        return transport;
    }
    catch (const zmq::error_t& e) {
        LogError << "Failed to open IPC controller endpoint" << e.what();
        return nullptr;
    }
}

void ControlTransport::on_event_connected(const zmq_event_t& event, const char*)
{
    peer_fd_ = event.value;
}

void ControlTransport::on_event_disconnected(const zmq_event_t& event, const char*)
{
    if (peer_fd_ == event.value) {
        disconnected_ = true;
    }
}

bool ControlTransport::read_monitor_events()
{
    try {
        while (check_event(0)) {
        }
        return true;
    }
    catch (const zmq::error_t& e) {
        if (e.num() == EINTR) {
            return true;
        }
        LogError << "Failed to read IPC controller monitor" << e.what();
        return false;
    }
}

bool ControlTransport::connected()
{
    if (!zmq_sock_ || disconnected_ || !read_monitor_events()) {
        return false;
    }
    return !disconnected_ && peer_fd_.has_value();
}

bool ControlTransport::poll(zmq::pollitem_t& item, std::optional<Clock::time_point> deadline)
{
    // A Provider can wait indefinitely between requests. Its sends still need a deadline.
    const auto send_deadline = listening_ && item.events == ZMQ_POLLOUT ? Clock::now() + kOperationTimeout : Clock::time_point::max();
    for (;;) {
        if ((stop_ && stop_()) || !read_monitor_events()) {
            return false;
        }
        const auto now = Clock::now();
        const auto effective_deadline =
            deadline ? std::min({ deadline_, send_deadline, *deadline }) : std::min(deadline_, send_deadline);
        if (now >= effective_deadline) {
            return false;
        }
        // The last reply may already be buffered when the host observes a disconnect.
        if (disconnected_ && (listening_ || item.events != ZMQ_POLLIN)) {
            return false;
        }
        const auto interval = std::min(kPollInterval, std::chrono::ceil<std::chrono::milliseconds>(effective_deadline - now));
        const int count = zmq_poll(&item, 1, disconnected_ ? 0L : static_cast<long>(interval.count()));
        if (count < 0) {
            const int error = zmq_errno();
            if (error == EINTR) {
                continue;
            }
            LogError << "Failed to poll IPC controller" << zmq_strerror(error);
            return false;
        }
        if (item.revents & item.events) {
            return true;
        }
        if (disconnected_) {
            return false;
        }
    }
}

std::optional<ControlResponse> ControlTransport::request(const std::string& op, json::value args)
{
    if (!zmq_sock_ || disconnected_) {
        return std::nullopt;
    }
    deadline_ = std::chrono::steady_clock::now() + (op == "connect" ? kConnectTimeout : kOperationTimeout);
    recved_images_.clear();

    const ControlRequest req { .op = op, .args = std::move(args), ._req_id = ++req_id_ };
    std::optional<json::value> msg;
    try {
        if (!send(req)) {
            return std::nullopt;
        }
        msg = recv();
        if (op == "screencap" && msg && msg->is<ImageHeader>()) {
            const auto header = msg->as<ImageHeader>();
            if (header._ImageHeader != 1 || header.type != CV_8UC3 || header.uuid.empty() || header.rows <= 0 || header.cols <= 0
                || header.size != static_cast<uint64_t>(header.rows) * header.cols * 3 || !handle_image(header)) {
                return std::nullopt;
            }
            msg = recv();
        }
    }
    catch (const std::exception& e) {
        LogError << "Failed to exchange IPC controller request" << e.what();
        return std::nullopt;
    }

    if (!msg || !msg->is<ControlResponse>()) {
        return std::nullopt;
    }
    auto resp = msg->as<ControlResponse>();
    if (resp._ControlResponse != 1 || resp._resp_id != req._req_id || !resp.payload.is_object()) {
        return std::nullopt;
    }
    return resp;
}

MAA_AGENT_NS_END
