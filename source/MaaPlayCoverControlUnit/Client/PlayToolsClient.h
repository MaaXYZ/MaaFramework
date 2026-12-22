#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>

#include "Common/Conf.h"

MAA_CTRL_UNIT_NS_BEGIN

class PlayToolsClient
{
public:
    enum class TouchPhase : uint8_t
    {
        Began = 0,
        Moved = 1,
        Ended = 3,
    };

    PlayToolsClient();
    ~PlayToolsClient();

    PlayToolsClient(const PlayToolsClient&) = delete;
    PlayToolsClient& operator=(const PlayToolsClient&) = delete;

    bool connect(const std::string& address);
    void close();
    bool connected() const;

    struct WindowInfo
    {
        std::string bundle_id;
        uint16_t port = 0;
        int width = 0;
        int height = 0;
        int title_height = 0;

        bool operator==(const WindowInfo&) const = default;
    };

    bool window_info(WindowInfo& window);
    bool screencap(std::vector<uint8_t>& buffer, int& width, int& height);
    bool touch(TouchPhase phase, int x, int y, int contact);
    bool terminate();

    std::pair<int, int> screen_size() const;

private:
    bool open();
    bool exchange(std::string_view request, void* data, size_t size);

    static constexpr int MinimalVersion = 2;

    boost::asio::io_context context_;
    boost::asio::ip::tcp::socket socket_;
    std::string address_;
    std::string bundle_id_;
    uint16_t local_port_ = 0;
    std::pair<int, int> screen_size_ { 0, 0 };
};

MAA_CTRL_UNIT_NS_END
