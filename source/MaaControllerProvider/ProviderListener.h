#pragma once

#include "MaaAgent/ControlTransport.h"

namespace maa_provider
{
class ProviderListener final : private MAA_AGENT_NS::ControlTransport
{
public:
    explicit ProviderListener(std::function<bool()> stop);
    ~ProviderListener() override;

    std::string listen();
    static std::unique_ptr<ProviderListener>
        reject_peer(std::unique_ptr<ProviderListener> listener, const std::optional<MAA_AGENT_NS::ControlRequest>& request);
    void accept_peer();
    std::optional<MAA_AGENT_NS::ControlRequest> receive_request();
    bool reply(const MAA_AGENT_NS::ControlRequest& req, bool ok, json::value result = json::object { });
    using Transceiver::send_image;

private:
    int duplicate_listening_socket() const;
    void configure_pair_socket() override;
    void on_event_listening(const zmq_event_t& event, const char*) override;
    void on_event_accepted(const zmq_event_t& event, const char*) override;

    bool awaiting_handshake_ = true;
    int listening_fd_ = -1;
    int inherited_fd_ = -1;
};
} // namespace maa_provider
