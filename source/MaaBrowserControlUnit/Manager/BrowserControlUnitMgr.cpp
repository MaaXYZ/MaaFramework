#include "BrowserControlUnitMgr.h"

#include <algorithm>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

BrowserControlUnitMgr::BrowserControlUnitMgr(std::string target_id, MaaBrowserInputMethod input_method, std::filesystem::path user_data_dir)
    : input_method_(input_method)
    , user_data_dir_(std::move(user_data_dir))
    , target_id_(std::move(target_id))
{
}

bool BrowserControlUnitMgr::list_pages(json::array& pages)
{
    if (!client_ || !client_->connected()) {
        disconnect();
        client_ = std::make_unique<CdpClient>();
        if (!client_->open(user_data_dir_)) {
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
    if (target_id.empty() || connected()) {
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
    if (target_id_.empty() || !list_pages(pages)
        || std::ranges::none_of(pages, [this](const auto& page) { return page.get("target_id", "") == target_id_; })) {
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
    return { { "type", "browser" }, { "mode", "Attach" }, { "input_method", input_method_ } };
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
