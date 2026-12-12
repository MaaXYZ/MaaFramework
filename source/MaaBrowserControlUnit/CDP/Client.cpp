#include "Client.h"

#include <charconv>
#include <cstdlib>
#include <format>
#include <fstream>

#include <ixwebsocket/IXSocket.h>

#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
std::filesystem::path chrome_directory()
{
#ifdef _WIN32
    wchar_t root[32768];
    auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", root, static_cast<DWORD>(std::size(root)));
    if (length && length < std::size(root)) {
        return std::filesystem::path(root) / "Google/Chrome/User Data";
    }
#else
    const char* home = std::getenv("HOME");
#ifdef __APPLE__
    if (home && *home) {
        return std::filesystem::path(home) / "Library/Application Support/Google/Chrome";
    }
#else
    for (auto name : { "CHROME_CONFIG_HOME", "XDG_CONFIG_HOME" }) {
        if (auto root = std::getenv(name); root && *root) {
            return std::filesystem::path(root) / "google-chrome";
        }
    }
    if (home && *home) {
        return std::filesystem::path(home) / ".config/google-chrome";
    }
#endif
#endif
    return {};
}

bool read_port(const std::filesystem::path& directory, uint16_t& port, std::string& path)
{
    if (directory.empty()) {
        return false;
    }
    std::ifstream file(directory / "DevToolsActivePort", std::ios::binary);
    char data[512];
    file.read(data, sizeof(data));
    if (!file.eof()) {
        return false;
    }

    std::string_view content(data, static_cast<size_t>(file.gcount()));
    auto end = content.find_first_of("\r\n");
    auto start = content.find_first_not_of("\r\n", end);
    if (start == content.npos) {
        return false;
    }
    auto [ptr, ec] = std::from_chars(data, data + end, port);
    if (ec != std::errc() || ptr != data + end || port == 0) {
        return false;
    }
    auto last = content.find_first_of("\r\n", start);
    if (content.find_first_not_of("\r\n", last) != content.npos) {
        return false;
    }
    path = content.substr(start, last - start);
    constexpr std::string_view prefix = "/devtools/browser/";
    return path == "/devtools/browser"
           || (path.starts_with(prefix) && path.size() > prefix.size()
               && path.find_first_not_of("0123456789abcdefABCDEF-", prefix.size()) == std::string::npos);
}
} // namespace

CdpClient::~CdpClient()
{
    if (reader_.joinable()) {
        socket_.close();
        reader_.join();
    }
}

bool CdpClient::open(const std::filesystem::path& user_data_dir)
{
    uint16_t port = 0;
    std::string path;
    if (!read_port(user_data_dir.empty() ? chrome_directory() : user_data_dir, port, path)) {
        LogError << "Cannot read Chrome DevToolsActivePort. Enable chrome://inspect/#remote-debugging";
        return false;
    }

    // Upgrade an already connected loopback socket so HTTP redirects cannot change the endpoint.
    auto tcp = std::make_unique<ix::Socket>();
    std::string error;
    std::atomic_bool cancel = false;
    if (!tcp->init(error) || !tcp->connect("127.0.0.1", port, error, ix::makeCancellationRequestWithTimeout(3, cancel))) {
        LogError << "Cannot connect to Chrome";
        return false;
    }
    socket_.configure({}, {}, true, -1, {}, 64 * 1024 * 1024);
    const auto url = std::format("ws://127.0.0.1:{}{}", port, path);
    if (!socket_.connectToUrl(url, { { "User-Agent", "MaaFramework" } }, 60, { "Origin" }, std::move(tcp)).success) {
        LogError << "Chrome did not accept the debugging connection";
        return false;
    }
    reader_ = std::thread(&CdpClient::receive, this);
    return true;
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
    if (msg->get("method", "") == "Target.detachedFromTarget" || msg->get("method", "") == "Inspector.detached") {
        closed_ = true;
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
