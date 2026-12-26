#include "Client.h"

#include <algorithm>
#include <chrono>

#include <ixwebsocket/IXSocket.h>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
bool is_normal_page(const json::value& info)
{
    return info.get("type", "") == "page" && info.get("subtype", "").empty();
}

bool is_web_page(const json::value& info)
{
    const auto url = info.get("url", "");
    return is_normal_page(info) && (url.starts_with("https://") || url.starts_with("http://"));
}
} // namespace

CdpClient::~CdpClient()
{
    {
        std::scoped_lock lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_all();
    if (reader_.joinable()) {
        socket_.close();
        reader_.join();
    }
}

bool CdpClient::open(const CdpEndpoint& endpoint, int timeout)
{
    {
        std::scoped_lock lock(mutex_);
        if (reader_.joinable() || closed_ || stopping_) {
            return false;
        }
    }
    // Upgrade an already connected socket so redirects cannot change the endpoint.
    auto tcp = std::make_unique<ix::Socket>();
    std::string error;
    std::atomic_bool cancel = false;
    if (!tcp->init(error) || !tcp->connect(endpoint.host, endpoint.port, error, ix::makeCancellationRequestWithTimeout(3, cancel))) {
        LogError << "Cannot connect to Chrome";
        return false;
    }
    socket_.configure({ }, { }, true, -1, { }, 64 * 1024 * 1024);
    const auto url = "ws://" + endpoint.authority() + endpoint.path;
    if (!socket_.connectToUrl(url, { { "User-Agent", "MaaFramework" } }, timeout, { "Origin" }, std::move(tcp)).success) {
        LogError << "Chrome did not accept the debugging connection";
        return false;
    }
    try {
        reader_ = std::thread(&CdpClient::receive, this);
    }
    catch (const std::system_error&) {
        socket_.closeSocket();
        LogError << "Cannot start CDP reader";
        return false;
    }
    return true;
}

bool CdpClient::list_pages(MaaBrowserPageCallback callback, void* arg)
{
    auto result = call("Target.getTargets");
    if (!result || !result->exists("targetInfos") || !(*result)["targetInfos"].is_array()) {
        return false;
    }

    for (const auto& info : (*result)["targetInfos"].as_array()) {
        const auto id = info.get("targetId", "");
        if (id.empty() || id.find('\0') != std::string::npos || !is_web_page(info)) {
            continue;
        }
        callback(id.c_str(), info.get("title", "").c_str(), info.get("url", "").c_str(), arg);
    }
    return true;
}

bool CdpClient::has_web_page(const std::string& target_id)
{
    auto result = call("Target.getTargetInfo", { { "targetId", target_id } });
    return result && result->get("targetInfo", "targetId", "") == target_id && is_web_page((*result)["targetInfo"]);
}

std::optional<bool> CdpClient::has_any_page()
{
    auto result = call("Target.getTargets");
    if (!result || !result->exists("targetInfos") || !(*result)["targetInfos"].is_array()) {
        return std::nullopt;
    }
    return std::ranges::any_of((*result)["targetInfos"].as_array(), is_normal_page);
}

std::string CdpClient::startup_blank_page()
{
    auto result = call("Target.getTargets");
    if (!result || !result->exists("targetInfos") || !(*result)["targetInfos"].is_array()) {
        return { };
    }
    std::string startup_id;
    for (const auto& info : (*result)["targetInfos"].as_array()) {
        if (!is_normal_page(info) || info.get("url", "") != "about:blank") {
            continue;
        }
        // Restored blank tabs cannot be distinguished from the startup tab.
        if (!startup_id.empty()) {
            return { };
        }
        startup_id = info.get("targetId", "");
    }
    return startup_id;
}

std::string CdpClient::attach_to_page(const std::string& target_id)
{
    // The selected tab may have closed or navigated since discovery.
    if (!has_web_page(target_id)) {
        return { };
    }
    auto attached = call("Target.attachToTarget", { { "targetId", target_id }, { "flatten", true } });
    return attached ? attached->get("sessionId", "") : "";
}

bool CdpClient::start_screencast(const std::string& session)
{
    // Chrome acknowledges the command before a background tab resumes compositing.
    // A static page may never send a frame, so bound the wait before taking the full-size screenshot.
    {
        std::scoped_lock lock(mutex_);
        frame_ready_ = false;
    }
    if (!call("Page.startScreencast", { { "maxWidth", 2 }, { "maxHeight", 2 } }, session)) {
        return false;
    }
    std::unique_lock lock(mutex_);
    ready_.wait_for(lock, std::chrono::milliseconds(100), [this] { return closed_ || frame_ready_; });
    return !closed_;
}

void CdpClient::set_on_detached(std::function<void()> callback)
{
    std::scoped_lock lock(mutex_);
    on_detached_ = std::move(callback);
}

bool CdpClient::connected() const
{
    std::scoped_lock lock(mutex_);
    return !closed_ && socket_.getReadyState() == ix::WebSocketTransport::ReadyState::OPEN;
}

void CdpClient::receive()
{
    using Transport = ix::WebSocketTransport;
    try {
        while (connected()) {
            auto result = socket_.poll();
            socket_.dispatch(result, [this](const std::string& msg, size_t, bool error, Transport::MessageKind kind) {
                if (!error && kind == Transport::MessageKind::MSG_TEXT) {
                    on_message(msg);
                }
            });
        }
    }
    catch (const std::exception&) {
        LogError << "Failed to read Chrome response";
    }
    socket_.closeSocket();
    std::function<void()> on_detached;
    {
        std::unique_lock lock(mutex_);
        closed_ = true;
        ready_.notify_all();
        if (detached_ && !stopping_ && on_detached_) {
            // Give Chrome a brief window to exit on its own before probing for a windowless linger.
            ready_.wait_for(lock, std::chrono::milliseconds(100), [this] { return stopping_; });
            if (!stopping_) {
                on_detached = on_detached_;
            }
        }
    }
    if (on_detached) {
        on_detached();
    }
}

void CdpClient::on_message(const std::string& message)
{
    auto msg = json::parse(message);
    if (!msg || !msg->is_object()) {
        return;
    }
    std::scoped_lock lock(mutex_);
    // Each browser socket owns exactly one page session.
    const auto method = msg->get("method", "");
    if (method == "Target.detachedFromTarget" || method == "Inspector.detached") {
        detached_ = true;
        closed_ = true;
    }
    else if (method == "Page.screencastFrame" && msg->get("sessionId", "") == session_) {
        frame_ready_ = true;
    }
    else if (msg->get("id", int64_t(-1)) == id_ && msg->get("sessionId", "") == session_) {
        response_ = std::move(msg);
    }
    else {
        return;
    }
    ready_.notify_one();
}

std::optional<json::value> CdpClient::call(const std::string& method, json::object params, const std::string& session)
{
    std::unique_lock lock(mutex_);
    if (closed_) {
        return std::nullopt;
    }
    response_.reset();
    session_ = session;
    json::object request { { "id", ++id_ }, { "method", method }, { "params", std::move(params) } };
    if (!session.empty()) {
        request["sessionId"] = session;
    }
    lock.unlock();
    bool sent = socket_.sendText(request.dumps(), nullptr).success;
    lock.lock();
    if (!sent || !ready_.wait_for(lock, std::chrono::seconds(10), [this] { return closed_ || response_.has_value(); })) {
        LogError << "CDP command failed or timed out" << VAR(method);
        closed_ = true;
        lock.unlock();
        socket_.close();
        return std::nullopt;
    }
    if (closed_ || !response_ || !response_->exists("result") || !(*response_)["result"].is_object()) {
        LogError << "CDP command rejected" << VAR(method);
        return std::nullopt;
    }
    return std::move((*response_)["result"]);
}

MAA_CTRL_UNIT_NS_END
