#include "Endpoint.h"

#include <charconv>
#include <format>
#include <fstream>

#include <ixwebsocket/IXHttpClient.h>
#include <ixwebsocket/IXUrlParser.h>
#include <meojson/json.hpp>

MAA_CTRL_UNIT_NS_BEGIN

std::optional<CdpEndpoint> CdpEndpoint::from_profile(const std::filesystem::path& directory)
{
    if (directory.empty()) {
        return std::nullopt;
    }
    std::ifstream file(directory / "DevToolsActivePort", std::ios::binary);
    char data[512];
    file.read(data, sizeof(data));
    if (!file.eof()) {
        return std::nullopt;
    }

    std::string_view content(data, static_cast<size_t>(file.gcount()));
    auto end = content.find_first_of("\r\n");
    auto start = content.find_first_not_of("\r\n", end);
    if (start == content.npos) {
        return std::nullopt;
    }
    uint16_t port = 0;
    auto [ptr, ec] = std::from_chars(data, data + end, port);
    if (ec != std::errc() || ptr != data + end || port == 0) {
        return std::nullopt;
    }
    auto last = content.find_first_of("\r\n", start);
    if (content.find_first_not_of("\r\n", last) != content.npos) {
        return std::nullopt;
    }
    auto path = content.substr(start, last - start);
    constexpr std::string_view prefix = "/devtools/browser/";
    if (path != "/devtools/browser"
        && (!path.starts_with(prefix) || path.size() == prefix.size()
            || path.find_first_not_of("0123456789abcdefABCDEF-", prefix.size()) != std::string_view::npos)) {
        return std::nullopt;
    }
    return CdpEndpoint { "127.0.0.1", port, std::string(path) };
}

std::optional<CdpEndpoint> CdpEndpoint::parse(const std::string& url)
{
    std::string scheme;
    std::string query;
    CdpEndpoint endpoint;
    if (url.find_first_of("@#\\ \t\r\n") != std::string::npos
        || !ix::UrlParser::parse(url, scheme, endpoint.host, endpoint.path, query, endpoint.port) || endpoint.port <= 0
        || endpoint.port > 65535) {
        return std::nullopt;
    }
    if (scheme == "http" && (endpoint.path == "/" || endpoint.path == "/json/version")) {
        endpoint.path.clear();
        return endpoint;
    }
    constexpr std::string_view prefix = "/devtools/browser/";
    if (scheme == "ws"
        && (endpoint.path == "/devtools/browser" || (endpoint.path.starts_with(prefix) && endpoint.path.size() > prefix.size()))) {
        return endpoint;
    }
    return std::nullopt;
}

std::string CdpEndpoint::authority() const
{
    return host.find(':') != std::string::npos ? std::format("[{}]:{}", host, port) : std::format("{}:{}", host, port);
}

bool CdpEndpoint::discover()
{
    if (!path.empty()) {
        return true;
    }
    ix::HttpClient http;
    auto args = http.createRequest();
    args->followRedirects = false;
    args->compress = false;
    args->connectTimeout = 3;
    args->transferTimeout = 5;
    args->onProgressCallback = [](int current, int total) {
        return current <= 65536 && total <= 65536;
    };
    auto response = http.get("http://" + authority() + "/json/version", args);
    if (!response || response->statusCode != 200 || response->errorCode != ix::HttpErrorCode::Ok || response->body.size() > 65536) {
        return false;
    }

    auto version = json::parse(response->body);
    auto ws = version ? parse(version->get("webSocketDebuggerUrl", "")) : std::nullopt;
    if (!ws || ws->path.empty()) {
        return false;
    }
    // Port forwarding can change the authority. Only use the path advertised by Chrome.
    path = std::move(ws->path);
    return true;
}

MAA_CTRL_UNIT_NS_END
