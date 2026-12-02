#include <array>
#include <chrono>
#include <string>

#include "MaaAgent/Transceiver.h"

namespace
{
class Receiver : public MAA_AGENT_NS::Transceiver
{
public:
    using Transceiver::init_tcp_socket;
    using Transceiver::recv;
    using Transceiver::set_timeout;

private:
    bool handle_inserted_request(const json::value&) override { return false; }
};
} // namespace

int main()
{
    Receiver receiver;
    const auto port = receiver.init_tcp_socket(0, true);
    zmq::context_t context;
    zmq::socket_t peer(context, zmq::socket_type::pair);
    peer.set(zmq::sockopt::linger, 0);
    peer.set(zmq::sockopt::sndtimeo, 1000);
    peer.connect("tcp://127.0.0.1:" + std::to_string(port));

    // Wait until the TCP connection is ready before measuring a receive timeout.
    const auto send_json = [&](const json::value& message) {
        return peer.send(zmq::buffer(message.dumps()), zmq::send_flags::none).has_value();
    };
    receiver.set_timeout(std::chrono::seconds(1));
    if (!send_json(json::object { { "ready", true } }) || !receiver.recv()) {
        return 1;
    }

    const MAA_AGENT_NS::ImageHeader header { .uuid = "late", .rows = 1, .cols = 1, .type = CV_8UC3, .size = 3 };
    receiver.set_timeout(std::chrono::milliseconds(100));
    const MAA_AGENT_NS::StartUpRequest request {};
    if (!send_json(header) || receiver.send_and_recv<MAA_AGENT_NS::StartUpResponse>(request)) {
        return 2;
    }

    // Older peers send a separate pixel frame. A later receive must still recognize it.
    const std::array<uint8_t, 3> pixels { 0x80, 0x11, 0xFF };
    receiver.set_timeout(std::chrono::seconds(1));
    const MAA_AGENT_NS::StartUpResponse next { .version = "next response" };
    if (!peer.send(zmq::buffer(pixels), zmq::send_flags::none) || !send_json(next)) {
        return 3;
    }
    const auto response = receiver.send_and_recv<MAA_AGENT_NS::StartUpResponse>(request);
    const auto image = receiver.get_image_cache(header.uuid);
    if (!response || response->version != next.version || image.rows != 1 || image.cols != 1 || image.type() != CV_8UC3
        || image.at<cv::Vec3b>(0, 0) != cv::Vec3b(pixels[0], pixels[1], pixels[2])) {
        return 4;
    }
    return 0;
}
