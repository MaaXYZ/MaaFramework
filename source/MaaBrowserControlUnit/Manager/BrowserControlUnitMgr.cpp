#include "BrowserControlUnitMgr.h"

#include "BrowserProcess.h"
#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

BrowserControlUnitMgr::BrowserControlUnitMgr(std::string target_id, MaaBrowserInputMethod input_method, BrowserConfig config)
    : input_method_(input_method)
    , config_(std::move(config))
    , target_id_(std::move(target_id))
{
}

BrowserControlUnitMgr::~BrowserControlUnitMgr() = default;

bool BrowserControlUnitMgr::connect()
{
    std::scoped_lock lock(mutex_);
    if (connected()) {
        return true;
    }

    {
        std::scoped_lock state_lock(state_mutex_);
        session_.clear();
    }
    client_.reset();
    std::unique_ptr<CdpClient> client;
    if (config_.mode == MaaBrowserConnectionMode_Launch) {
        if (!process_) {
            process_ = std::make_unique<BrowserProcess>();
        }
        if (!process_->connect(config_, client, target_id_)) {
            return false;
        }
        client->set_on_detached([process = process_.get()] { process->close_if_idle(); });
    }
    else {
        client = std::make_unique<CdpClient>();
        if (!config_.open_existing(*client)) {
            return false;
        }
    }

    auto session = client->attach_to_page(target_id_);
    if (session.empty()) {
        LogError << "Cannot attach to the selected browser page";
        return false;
    }
    if (config_.width
        && !client->call(
            "Emulation.setDeviceMetricsOverride",
            { { "width", config_.width }, { "height", config_.height }, { "deviceScaleFactor", 1 }, { "mobile", false } },
            session)) {
        return false;
    }

    touches_.clear();
    buttons_ = modifiers_ = 0;
    cursor_ = { };
    scale_ = 0;
    std::scoped_lock state_lock(state_mutex_);
    client_ = std::move(client);
    session_ = std::move(session);
    return true;
}

bool BrowserControlUnitMgr::connected() const
{
    std::scoped_lock lock(state_mutex_);
    return !session_.empty() && client_->connected();
}

bool BrowserControlUnitMgr::request_uuid(std::string& uuid)
{
    std::scoped_lock lock(state_mutex_);
    if (session_.empty()) {
        return false;
    }
    uuid = target_id_;
    return true;
}

MaaControllerFeature BrowserControlUnitMgr::get_features() const
{
    return MaaControllerFeature_UseMouseDownAndUpInsteadOfClick | MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick;
}

json::object BrowserControlUnitMgr::get_info() const
{
    return { { "type", "browser" }, { "mode", config_.mode_name() }, { "input_method", input_method_ } };
}

bool BrowserControlUnitMgr::dispatch(const std::string& method, json::object params)
{
    return !session_.empty() && client_->call(method, std::move(params), session_).has_value();
}

MAA_CTRL_UNIT_NS_END
