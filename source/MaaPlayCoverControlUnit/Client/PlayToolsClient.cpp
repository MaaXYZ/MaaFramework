#include "PlayToolsClient.h"

#include <array>
#include <boost/asio.hpp>
#include <chrono>
#include <cmath>
#include <cstring>
#include <sstream>
#include <tuple>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#endif

#include "MaaUtils/Logger.h"

using boost::asio::ip::tcp;
using namespace std::string_view_literals;

MAA_CTRL_UNIT_NS_BEGIN

PlayToolsClient::PlayToolsClient()
    : socket_(context_)
{
}

PlayToolsClient::~PlayToolsClient()
{
    close();
}

bool PlayToolsClient::connect(const std::string& address)
{
    if (address_ != address) {
        close();
        address_ = address;
    }

    return open();
}

void PlayToolsClient::close()
{
    screen_size_ = { 0, 0 };
    bundle_id_.clear();
    local_port_ = 0;

    if (!socket_.is_open()) {
        return;
    }

    boost::system::error_code ec;
    socket_.shutdown(tcp::socket::shutdown_both, ec);
    if (ec && ec != boost::asio::error::not_connected) {
        LogWarn << "Error during socket shutdown:" << ec.message();
    }

    ec.clear();
    socket_.close(ec);
    if (ec) {
        LogWarn << "Error during socket close:" << ec.message();
    }
}

bool PlayToolsClient::connected() const
{
    return socket_.is_open() && screen_size_.first > 0;
}

std::pair<int, int> PlayToolsClient::screen_size() const
{
    return screen_size_;
}

bool PlayToolsClient::open()
{
    if (connected()) {
        return true;
    }

    std::string host, port;
    std::stringstream ss(address_);
    std::getline(ss, host, ':');
    std::getline(ss, port);

    if (host.empty() || port.empty()) {
        LogError << "Invalid address format:" << address_;
        return false;
    }

    tcp::resolver resolver(context_);

    boost::system::error_code ec;
    auto endpoints = resolver.resolve(host, port, ec);
    if (ec) {
        LogError << "Cannot resolve address" << address_ << ec.message();
        return false;
    }
    boost::asio::connect(socket_, endpoints, ec);
    if (ec) {
        LogError << "Cannot connect to" << address_ << ec.message();
        close();
        return false;
    }
    char signature[4];
    uint32_t version = 0;
    std::array<uint16_t, 2> size;
    if (!exchange("MAA\0"sv, signature, sizeof(signature)) || std::memcmp(signature, "OKAY", 4) != 0
        || !exchange("\0\4VERN"sv, &version, sizeof(version)) || ntohl(version) < MinimalVersion
        || !exchange("\0\4SIZE"sv, size.data(), sizeof(size)) || !size[0] || !size[1]) {
        LogError << "PlayTools handshake failed";
        close();
        return false;
    }
    screen_size_ = { ntohs(size[0]), ntohs(size[1]) };
    // Only MaaTools v3+ on this Mac can identify a local game window.
    const auto peer = socket_.remote_endpoint(ec);
    if (!ec && ntohl(version) >= 3 && peer.address().is_loopback()) {
        local_port_ = peer.port();
    }
    LogInfo << "PlayTools" << ntohl(version) << VAR(screen_size_.first) << VAR(screen_size_.second);
    return true;
}

bool PlayToolsClient::exchange(std::string_view request, void* data, size_t size)
{
    // A missing reply must not block the controller or leave a partial reply for the next command.
    context_.restart();
    boost::system::error_code ec;
    boost::asio::async_write(socket_, boost::asio::buffer(request), [&](auto error, size_t) {
        if (error) {
            ec = error;
            return;
        }
        boost::asio::async_read(socket_, boost::asio::buffer(data, size), [&](auto result, size_t) { ec = result; });
    });
    context_.run_for(std::chrono::seconds(5));
    if (!context_.stopped()) {
        // Drain pending handlers before the caller's buffers go out of scope.
        socket_.close(ec);
        context_.run();
        ec = boost::asio::error::timed_out;
    }
    if (ec) {
        LogError << "PlayTools exchange failed" << ec.message();
        close();
        return false;
    }
    return true;
}

bool PlayToolsClient::window_info(WindowInfo& window)
{
    if (!open() || !local_port_) {
        return false;
    }
    if (bundle_id_.empty()) {
        uint32_t length = 0;
        if (!exchange("\0\4BNDL"sv, &length, sizeof(length)) || !length || ntohl(length) > 1024) {
            close();
            return false;
        }
        bundle_id_.resize(ntohl(length));
        if (!exchange({ }, bundle_id_.data(), bundle_id_.size())) {
            return false;
        }
    }

    // RECT returns window and content bounds in points. Scale the title bar to touch pixels.
    std::array<uint16_t, 8> bounds;
    if (!exchange("\0\4RECT"sv, bounds.data(), sizeof(bounds))) {
        return false;
    }
    const int frame = ntohs(bounds[3]);
    const int content = ntohs(bounds[7]);
    if (!content || frame < content || !bounds[6] || bounds[2] != bounds[6]) {
        return false;
    }
    const auto [width, height] = screen_size_;
    window = { bundle_id_, local_port_, width, height, static_cast<int>(std::lround(double(frame - content) * height / content)) };
    return true;
}

bool PlayToolsClient::screencap(std::vector<uint8_t>& buffer, int& width, int& height)
{
    uint32_t length = 0;
    if (!open() || !exchange("\0\4SCRN"sv, &length, sizeof(length))) {
        return false;
    }
    std::tie(width, height) = screen_size_;
    const size_t expected = static_cast<size_t>(width) * height * 4;
    if (ntohl(length) != expected) {
        LogError << "Invalid PlayTools screenshot size" << ntohl(length) << VAR(expected);
        close();
        return false;
    }
    buffer.resize(expected);
    return exchange({ }, buffer.data(), buffer.size());
}

bool PlayToolsClient::touch(TouchPhase phase, int x, int y, int contact)
{
    // PlayTools carries the contact in a single byte
    if (contact < 0 || contact > 0xFF) {
        LogWarn << "invalid touch contact" << VAR(contact);
        return false;
    }

    if (!open()) {
        return false;
    }

    uint16_t nx = htons(static_cast<uint16_t>(x));
    uint16_t ny = htons(static_cast<uint16_t>(y));
    uint8_t payload[6] = { static_cast<uint8_t>(phase), 0, 0, 0, 0, static_cast<uint8_t>(contact) };
    std::memcpy(payload + 1, &nx, sizeof(nx));
    std::memcpy(payload + 3, &ny, sizeof(ny));

    constexpr char request[6] = { 0, 10, 'T', 'U', 'C', 'H' };
    boost::system::error_code ec;
    boost::asio::write(socket_, boost::asio::buffer(request), ec);
    if (ec) {
        LogError << "Cannot send touch request:" << ec.message();
        close();
        return false;
    }
    boost::asio::write(socket_, boost::asio::buffer(payload, 6), ec);
    if (ec) {
        LogError << "Cannot send touch payload:" << ec.message();
        close();
        return false;
    }

    return true;
}

bool PlayToolsClient::terminate()
{
    if (!socket_.is_open()) {
        return true;
    }

    constexpr char request[6] = { 0, 4, 'T', 'E', 'R', 'M' };
    boost::system::error_code ec;
    boost::asio::write(socket_, boost::asio::buffer(request), ec);
    if (ec) {
        LogError << "Cannot terminate game:" << ec.message();
        return false;
    }

    return true;
}

MAA_CTRL_UNIT_NS_END
