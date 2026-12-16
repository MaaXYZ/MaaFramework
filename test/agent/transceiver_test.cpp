#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "MaaAgent/Transceiver.h"

#ifdef _WIN32
int test_ipc_socket_file();
#endif

namespace
{
using namespace std::chrono_literals;
using namespace MAA_AGENT_NS;

void require(bool condition, const char* message)
{
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

class TestTransport final : public Transceiver
{
public:
    explicit TestTransport(bool controller = false)
        : Transceiver(controller ? Protocol::Controller : Protocol::Agent)
    {
        init_tcp_socket(0, true);
        connect_peer();
    }

    using Transceiver::alive;
    using Transceiver::recv;
    using Transceiver::send;
    using Transceiver::set_timeout;

    void reset()
    {
        peer_.close();
        reset_socket();
        connect_peer();
    }

    std::string peer_recv(bool more)
    {
        zmq::message_t frame;
        require(peer_.recv(frame).has_value(), "missing frame");
        require(frame.more() == more, "unexpected multipart boundary");
        return frame.to_string();
    }

    void peer_send(const std::string& frame, bool more = false)
    {
        const auto flags = more ? zmq::send_flags::sndmore : zmq::send_flags::none;
        require(peer_.send(zmq::buffer(frame), flags).has_value(), "peer send failed");
    }

    int write_budget = -1;

private:
    void connect_peer()
    {
        set_timeout(5s);
        peer_ = zmq::socket_t(context_, zmq::socket_type::pair);
        peer_.set(zmq::sockopt::linger, 0);
        peer_.set(zmq::sockopt::sndtimeo, 5000);
        peer_.set(zmq::sockopt::rcvtimeo, 5000);
        peer_.connect(ipc_addr_);
    }

    bool poll(zmq::pollitem_t& item) override
    {
        if (item.events == ZMQ_POLLOUT && write_budget >= 0) {
            if (!write_budget) {
                return false;
            }
            --write_budget;
        }
        return Transceiver::poll(item);
    }

    bool handle_inserted_request(const json::value&) override { return false; }

    zmq::context_t context_;
    zmq::socket_t peer_;
};

void test_agent_images()
{
    TestTransport transport;
    const cv::Mat image(2, 3, CV_8UC1, cv::Scalar(42));
    const std::vector<uint8_t> encoded { 0x89, 0, 0x50, 0xff };
    // Make only one writable poll succeed per image. A second poll would time out after the header.
    transport.write_budget = 1;
    const auto raw_id = transport.send_image(image);
    require(!raw_id.empty(), "raw image send interrupted after header");
    transport.write_budget = 1;
    const auto encoded_id = transport.send_image_encoded(encoded);
    require(!encoded_id.empty(), "encoded image send interrupted after header");
    require(transport.send_image_encoded(encoded).empty(), "image sent despite timeout");
    transport.write_budget = -1;
    require(transport.send(ShutDownRequest {}), "send after image failed");

    const auto raw_header = transport.peer_recv(true);
    const auto pixels = transport.peer_recv(false);
    const auto encoded_header = transport.peer_recv(true);
    const auto bytes = transport.peer_recv(false);
    const auto request = transport.peer_recv(false);

    // Older agents send each frame as an independent message.
    for (bool multipart : { true, false }) {
        transport.peer_send(raw_header, multipart);
        transport.peer_send(pixels);
        transport.peer_send(encoded_header, multipart);
        transport.peer_send(bytes);
        transport.peer_send(request);

        const auto message = transport.recv();
        require(message && message->is<ShutDownRequest>(), "lost request following image frames");
        const auto cached = transport.get_image_cache(raw_id);
        require(
            cached.size() == image.size() && cached.type() == image.type() && std::memcmp(cached.data, image.data, image.total()) == 0,
            "raw image cache mismatch");
        require(transport.get_image_encoded_cache(encoded_id) == encoded, "encoded image cache mismatch");
    }

    for (const auto* header : { &raw_header, &encoded_header }) {
        transport.peer_send(*header);
        transport.set_timeout(200ms);
        require(!transport.recv(false), "accepted an incomplete legacy image");
        require(!transport.alive() && !transport.recv(false) && !transport.send(ShutDownRequest {}), "reused a desynchronized socket");
        transport.reset();
        transport.peer_send(request);
        const auto recovered = transport.recv();
        require(recovered && recovered->is<ShutDownRequest>(), "reset did not restore the session");
    }
}

void test_controller_images()
{
    TestTransport transport(true);
    const auto id = transport.send_image(cv::Mat(1, 1, CV_8UC3, cv::Scalar(1, 2, 3)));
    require(!id.empty(), "controller image send failed");
    const auto header = json::parse(transport.peer_recv(false));
    require(header && header->is<ImageHeader>() && header->as<ImageHeader>().uuid == id, "invalid controller image header");
    require(transport.peer_recv(false) == "\x01\x02\x03", "invalid controller image payload");
}
} // namespace

int main()
{
#ifdef _WIN32
    if (int result = test_ipc_socket_file()) {
        std::fprintf(stderr, "IPC file cleanup failed at step %d\n", result);
        return result;
    }
#endif
    test_agent_images();
    test_controller_images();
    return 0;
}
