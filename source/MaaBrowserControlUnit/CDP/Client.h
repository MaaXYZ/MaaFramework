#pragma once

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include <ixwebsocket/IXWebSocketTransport.h>
#include <meojson/json.hpp>

#include "CDP/Endpoint.h"

MAA_CTRL_UNIT_NS_BEGIN

struct BrowserPage
{
    std::string target_id;
    std::string title;
    std::string url;
};

// The control unit serializes calls. Only the reader runs concurrently.
class CdpClient
{
public:
    ~CdpClient();

    bool open(const CdpEndpoint& endpoint, int timeout = 5);
    bool connected() const;
    std::optional<std::vector<BrowserPage>> list_pages();
    bool start_screencast(const std::string& session);
    std::optional<json::value> call(const std::string& method, json::object params = {}, const std::string& session = {});

private:
    void receive();
    void on_message(const std::string& message);

    ix::WebSocketTransport socket_;
    std::thread reader_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    bool closed_ = false;
    bool frame_ready_ = false;
    int64_t id_ = 0;
    std::string session_;
    std::optional<json::value> response_;
};

MAA_CTRL_UNIT_NS_END
