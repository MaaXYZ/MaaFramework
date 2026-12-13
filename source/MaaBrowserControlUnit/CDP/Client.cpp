#include "Client.h"

#include <ixwebsocket/IXSocket.h>

#include "MaaUtils/Logger.h"

MAA_CTRL_UNIT_NS_BEGIN

CdpClient::~CdpClient()
{
    if (reader_.joinable()) {
        socket_.close();
        reader_.join();
    }
}

bool CdpClient::open(const CdpEndpoint& endpoint, int timeout)
{
    // Upgrade an already connected socket so redirects cannot change the endpoint.
    auto tcp = std::make_unique<ix::Socket>();
    std::string error;
    std::atomic_bool cancel = false;
    if (!tcp->init(error) || !tcp->connect(endpoint.host, endpoint.port, error, ix::makeCancellationRequestWithTimeout(3, cancel))) {
        LogError << "Cannot connect to Chrome";
        return false;
    }
    socket_.configure({}, {}, true, -1, {}, 64 * 1024 * 1024);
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

std::optional<std::vector<BrowserPage>> CdpClient::list_pages()
{
    auto result = call("Target.getTargets");
    if (!result || !result->exists("targetInfos") || !(*result)["targetInfos"].is_array()) {
        return std::nullopt;
    }

    std::vector<BrowserPage> pages;
    for (const auto& info : (*result)["targetInfos"].as_array()) {
        auto id = info.get("targetId", "");
        auto url = info.get("url", "");
        if (info.get("type", "") != "page" || id.empty() || id.find('\0') != std::string::npos || !info.get("subtype", "").empty()
            || (!url.starts_with("https://") && !url.starts_with("http://"))) {
            continue;
        }
        pages.push_back({ std::move(id), info.get("title", ""), std::move(url) });
    }
    return pages;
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
    std::scoped_lock lock(mutex_);
    closed_ = true;
    ready_.notify_one();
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
