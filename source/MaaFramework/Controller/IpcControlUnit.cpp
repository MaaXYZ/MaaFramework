#include "IpcControlUnit.h"

#include "MaaUtils/Logger.h"

#ifdef MAA_WITH_IPC_CONTROLLER

#include <charconv>
#include <mutex>
#include <string_view>

#include "MaaAgent/ControlTransport.h"

MAA_CTRL_NS_BEGIN

namespace
{
constexpr std::string_view kEndpointPrefix = "tcp://127.0.0.1:";

class IpcControlUnit final
    : public MAA_CTRL_UNIT_NS::ControlUnitAPI
    , public MAA_CTRL_UNIT_NS::ScrollableUnit
    , public MAA_CTRL_UNIT_NS::RelativeMovableUnit
{
public:
    IpcControlUnit(uint16_t port, std::string token)
        : port_(port)
        , token_(std::move(token))
    {
    }

    bool connect() override
    {
        std::unique_lock lock(mutex_);
        if (transport_ && transport_->connected()) {
            return true;
        }

        transport_.reset();
        uuid_.clear();
        features_ = MaaControllerFeature_None;

        // Construct the ZeroMQ context here so the factory only validates and copies the connection string.
        try {
            auto transport = std::make_unique<MAA_AGENT_NS::ControlTransport>();
            if (!transport->open(port_)) {
                return false;
            }

            auto response = transport->request("connect", { { "version", 1 }, { "token", token_ } });
            if (!response || !response->ok) {
                return false;
            }

            auto uuid = response->payload.find<std::string>("uuid");
            auto features = response->payload.find<std::string>("features");
            if (!uuid || uuid->empty() || !features || features->empty()) {
                return false;
            }

            MaaControllerFeature mask = 0;
            const char* end = features->data() + features->size();
            auto [ptr, err] = std::from_chars(features->data(), end, mask);
            if (err != std::errc() || ptr != end) {
                return false;
            }

            uuid_ = std::move(*uuid);
            features_ = mask;
            transport_ = std::move(transport);
            return true;
        }
        catch (const zmq::error_t& e) {
            LogError << "Failed to open IPC controller connection" << e.what();
            return false;
        }
    }

    bool connected() const override
    {
        std::unique_lock lock(mutex_);
        return transport_ && transport_->connected();
    }

    bool request_uuid(std::string& uuid) override
    {
        std::unique_lock lock(mutex_);
        uuid = uuid_;
        return !uuid.empty();
    }

    MaaControllerFeature get_features() const override
    {
        std::unique_lock lock(mutex_);
        return features_;
    }

    json::object get_info() const override { return { { "type", "ipc" }, { "connected", connected() } }; }

    bool screencap(cv::Mat& image) override
    {
        std::unique_lock lock(mutex_);
        if (!transport_) {
            return false;
        }

        auto response = transport_->request("screencap");
        if (!response) {
            transport_.reset();
            return false;
        }
        if (!response->ok) {
            return false;
        }

        auto uuid = response->payload.find<std::string>("image");
        if (!uuid || uuid->empty()) {
            return false;
        }

        cv::Mat frame = transport_->get_image_cache(*uuid);
        if (frame.empty() || frame.type() != CV_8UC3) {
            return false;
        }
        image = std::move(frame);
        return true;
    }

    bool start_app(const std::string& intent) override { return invoke("start_app", { { "intent", intent } }); }

    bool stop_app(const std::string& intent) override { return invoke("stop_app", { { "intent", intent } }); }

    bool click(int x, int y) override { return invoke("click", { { "x", x }, { "y", y } }); }

    bool swipe(int x1, int y1, int x2, int y2, int duration) override
    {
        return invoke("swipe", { { "x1", x1 }, { "y1", y1 }, { "x2", x2 }, { "y2", y2 }, { "duration", duration } });
    }

    bool touch_down(int contact, int x, int y, int pressure) override
    {
        return invoke("touch_down", { { "contact", contact }, { "x", x }, { "y", y }, { "pressure", pressure } });
    }

    bool touch_move(int contact, int x, int y, int pressure) override
    {
        return invoke("touch_move", { { "contact", contact }, { "x", x }, { "y", y }, { "pressure", pressure } });
    }

    bool touch_up(int contact) override { return invoke("touch_up", { { "contact", contact } }); }

    bool click_key(int key) override { return invoke("click_key", { { "key", key } }); }

    bool key_down(int key) override { return invoke("key_down", { { "key", key } }); }

    bool key_up(int key) override { return invoke("key_up", { { "key", key } }); }

    bool input_text(const std::string& text) override { return invoke("input_text", { { "text", text } }); }

    bool relative_move(int dx, int dy) override { return invoke("relative_move", { { "dx", dx }, { "dy", dy } }); }

    bool scroll(int dx, int dy) override { return invoke("scroll", { { "dx", dx }, { "dy", dy } }); }

    bool inactive() override { return invoke("inactive", json::object {}); }

private:
    bool invoke(const char* op, json::value args)
    {
        std::unique_lock lock(mutex_);
        if (!transport_) {
            return false;
        }

        auto response = transport_->request(op, std::move(args));
        if (!response) {
            // The Provider may already have performed the input. Only an explicit connect may reopen the channel.
            transport_.reset();
            return false;
        }
        return response->ok;
    }

    const uint16_t port_;
    const std::string token_;
    mutable std::mutex mutex_;
    std::unique_ptr<MAA_AGENT_NS::ControlTransport> transport_;
    std::string uuid_;
    MaaControllerFeature features_ = MaaControllerFeature_None;
};
} // namespace

std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> create_ipc_control_unit(const char* connection)
{
    auto config = connection ? json::parse(connection) : std::nullopt;
    if (!config || !config->is_object()) {
        return nullptr;
    }

    auto endpoint = config->find<std::string>("endpoint");
    auto token = config->find<std::string>("token");
    if (!endpoint || !endpoint->starts_with(kEndpointPrefix) || !token || token->empty()) {
        return nullptr;
    }

    uint16_t port = 0;
    const char* end = endpoint->data() + endpoint->size();
    auto [ptr, err] = std::from_chars(endpoint->data() + kEndpointPrefix.size(), end, port);
    if (err != std::errc() || ptr != end || port == 0) {
        return nullptr;
    }

    return std::make_shared<IpcControlUnit>(port, std::move(*token));
}

MAA_CTRL_NS_END

#else

MAA_CTRL_NS_BEGIN

std::shared_ptr<MAA_CTRL_UNIT_NS::ControlUnitAPI> create_ipc_control_unit(const char*)
{
    LogError << "IPC controller support is disabled in this build";
    return nullptr;
}

MAA_CTRL_NS_END

#endif // MAA_WITH_IPC_CONTROLLER
