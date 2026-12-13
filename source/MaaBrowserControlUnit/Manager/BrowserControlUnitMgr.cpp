#include "BrowserControlUnitMgr.h"

#include <algorithm>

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

bool BrowserControlUnitMgr::open()
{
    client_ = std::make_unique<CdpClient>();
    if (config_.mode != MaaBrowserConnectionMode_Launch) {
        return config_.open_existing(*client_);
    }
    if (!process_) {
        process_ = std::make_unique<BrowserProcess>();
    }
    return process_->connect(config_, *client_, target_id_);
}

bool BrowserControlUnitMgr::connect()
{
    std::scoped_lock lock(mutex_);
    if (connected()) {
        return true;
    }

    disconnect();
    if (!open()) {
        disconnect();
        return false;
    }

    // The tab may have disappeared or navigated since discovery.
    auto pages = client_->list_pages();
    if (!pages || std::ranges::find(*pages, target_id_, &BrowserPage::target_id) == pages->end()) {
        LogError << "Select an existing browser page before connecting";
        disconnect();
        return false;
    }
    auto result = client_->call("Target.attachToTarget", { { "targetId", target_id_ }, { "flatten", true } });
    auto session = result ? result->get("sessionId", "") : "";
    if (session.empty() || !client_->connected()) {
        disconnect();
        return false;
    }
    if (config_.width
        && !client_->call(
            "Emulation.setDeviceMetricsOverride",
            { { "width", config_.width }, { "height", config_.height }, { "deviceScaleFactor", 1 }, { "mobile", false } },
            session)) {
        disconnect();
        return false;
    }
    std::scoped_lock state_lock(state_mutex_);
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

void BrowserControlUnitMgr::disconnect()
{
    // Closing the debugger socket detaches the session without closing or navigating the user's tab.
    {
        std::scoped_lock lock(state_mutex_);
        session_.clear();
    }
    client_.reset();
    touches_.clear();
    buttons_ = modifiers_ = 0;
    cursor_ = {};
    scale_ = 1;
}

bool BrowserControlUnitMgr::inactive()
{
    std::scoped_lock lock(mutex_);
    disconnect();
    return true;
}

bool BrowserControlUnitMgr::dispatch(const std::string& method, json::object params)
{
    return !session_.empty() && client_->call(method, std::move(params), session_).has_value();
}

MAA_CTRL_UNIT_NS_END
