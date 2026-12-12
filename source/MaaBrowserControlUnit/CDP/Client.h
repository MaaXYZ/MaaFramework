#pragma once

#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <thread>

#include <ixwebsocket/IXWebSocketTransport.h>
#include <meojson/json.hpp>

#include "MaaControlUnit/MaaControlUnitDef.h"

MAA_CTRL_UNIT_NS_BEGIN

// The control unit serializes calls. Only the reader runs concurrently.
class CdpClient
{
public:
    ~CdpClient();

    bool open(const std::filesystem::path& user_data_dir);
    bool connected() const;
    std::optional<json::value> call(const std::string& method, json::object params = {}, const std::string& session = {});

private:
    void receive();
    void on_message(const std::string& message);

    ix::WebSocketTransport socket_;
    std::thread reader_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    bool closed_ = false;
    int64_t id_ = 0;
    std::string session_;
    std::optional<json::value> response_;
};

MAA_CTRL_UNIT_NS_END
