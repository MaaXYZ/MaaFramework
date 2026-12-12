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
    switch (config_.mode) {
    case MaaBrowserConnectionMode_Attach: {
        auto endpoint = CdpEndpoint::from_profile(config_.user_data_dir);
        if (!endpoint) {
            LogError << "Cannot read Chrome DevToolsActivePort. Enable chrome://inspect/#remote-debugging";
            return false;
        }
        return client_->open(*endpoint, 60);
    }
    case MaaBrowserConnectionMode_Launch:
        if (!process_) {
            process_ = std::make_unique<BrowserProcess>();
        }
        return process_->connect(config_, *client_, target_id_);
    case MaaBrowserConnectionMode_Endpoint: {
        auto endpoint = config_.endpoint;
        if (!endpoint.discover()) {
            LogError << "Cannot discover the browser WebSocket at the configured CDP endpoint";
            return false;
        }
        return client_->open(endpoint);
    }
    default:
        return false;
    }
}

bool BrowserControlUnitMgr::list_pages(json::array& pages)
{
    if (!client_ || !client_->connected()) {
        disconnect();
        if (!open()) {
            return false;
        }
    }
    auto result = client_->call("Target.getTargets");
    if (!result || !result->exists("targetInfos") || !(*result)["targetInfos"].is_array()) {
        return false;
    }

    pages.clear();
    for (const auto& info : (*result)["targetInfos"].as_array()) {
        auto id = info.get("targetId", "");
        auto url = info.get("url", "");
        if (info.get("type", "") != "page" || id.empty() || !info.get("subtype", "").empty()
            || (!url.starts_with("https://") && !url.starts_with("http://"))) {
            continue;
        }
        pages.emplace_back(json::object { { "target_id", id }, { "title", info.get("title", "") }, { "url", url } });
    }
    return true;
}

bool BrowserControlUnitMgr::find_pages(json::array& pages)
{
    std::scoped_lock lock(mutex_);
    if (connected()) {
        return false;
    }
    if (!list_pages(pages)) {
        disconnect();
        return false;
    }
    return true;
}

bool BrowserControlUnitMgr::set_target(const std::string& target_id)
{
    std::scoped_lock lock(mutex_);
    if (target_id.empty() || connected() || (config_.mode == MaaBrowserConnectionMode_Launch && target_id_.empty())) {
        return false;
    }
    if (!session_.empty()) {
        disconnect();
    }
    target_id_ = target_id;
    return true;
}

bool BrowserControlUnitMgr::connect()
{
    std::scoped_lock lock(mutex_);
    if (connected()) {
        return true;
    }

    // Revalidate the selected page even when its ID was supplied directly.
    json::array pages;
    if (target_id_.empty() && config_.mode != MaaBrowserConnectionMode_Launch) {
        LogError << "No browser page selected";
        disconnect();
        return false;
    }
    if (!list_pages(pages)) {
        disconnect();
        return false;
    }
    if (std::ranges::none_of(pages, [this](const auto& page) { return page.get("target_id", "") == target_id_; })) {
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
