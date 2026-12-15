#include "BrowserConfig.h"

#include <cstdlib>

#include <ixwebsocket/IXUrlParser.h>

#include "CDP/Client.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
std::filesystem::path default_directory(bool launch)
{
#ifdef _WIN32
    wchar_t root[32768];
    auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", root, static_cast<DWORD>(std::size(root)));
    if (length && length < std::size(root)) {
        return std::filesystem::path(root) / (launch ? "MaaFramework/Browser" : "Google/Chrome/User Data");
    }
#else
    const char* home = std::getenv("HOME");
#ifdef __APPLE__
    if (home && *home) {
        return std::filesystem::path(home) / "Library/Application Support" / (launch ? "MaaFramework/Browser" : "Google/Chrome");
    }
#else
    const auto* folder = launch ? "maaframework/browser" : "google-chrome";
    for (auto name : { "CHROME_CONFIG_HOME", "XDG_CONFIG_HOME" }) {
        if (auto root = std::getenv(name); root && *root) {
            return std::filesystem::path(root) / folder;
        }
    }
    if (home && *home) {
        return std::filesystem::path(home) / ".config" / folder;
    }
#endif
#endif
    return { };
}

bool has_value(const char* value)
{
    return value && *value;
}

bool web_url(const std::string& url)
{
    std::string scheme, host, path, query;
    int port = 0;
    return ix::UrlParser::parse(url, scheme, host, path, query, port) && (scheme == "http" || scheme == "https");
}
} // namespace

std::optional<BrowserConfig> BrowserConfig::parse(const MaaBrowserConnection* connection)
{
    const MaaBrowserConnection defaults { };
    const auto& options = connection ? *connection : defaults;
    const bool launch = options.mode == MaaBrowserConnectionMode_Launch;
    if (!launch && (has_value(options.url) || has_value(options.executable) || options.headless || options.width || options.height)) {
        return std::nullopt;
    }

    BrowserConfig result;
    result.mode = options.mode;
    if (options.mode == MaaBrowserConnectionMode_Endpoint) {
        if (has_value(options.user_data_dir) || !has_value(options.endpoint)) {
            return std::nullopt;
        }
        auto endpoint = CdpEndpoint::parse(options.endpoint);
        if (!endpoint) {
            return std::nullopt;
        }
        result.endpoint = std::move(*endpoint);
        return result;
    }
    if (has_value(options.endpoint) || (!launch && options.mode != MaaBrowserConnectionMode_Attach)) {
        return std::nullopt;
    }
    result.user_data_dir = has_value(options.user_data_dir) ? path(options.user_data_dir) : default_directory(launch);
    if (!launch) {
        return result;
    }

    if (!has_value(options.url) || !web_url(options.url) || options.headless > 1 || (options.width == 0) != (options.height == 0)
        || options.width < 0 || options.height < 0 || options.width > 16384 || options.height > 16384) {
        return std::nullopt;
    }
    std::error_code ec;
    if (result.user_data_dir.empty() || std::filesystem::equivalent(result.user_data_dir, default_directory(false), ec)) {
        return std::nullopt;
    }
    result.url = options.url;
    result.executable = path(options.executable ? options.executable : "");
    result.headless = options.headless;
    result.width = options.width;
    result.height = options.height;
    return result;
}

bool BrowserConfig::open_existing(CdpClient& client) const
{
    if (mode == MaaBrowserConnectionMode_Attach) {
        auto local = CdpEndpoint::from_profile(user_data_dir);
        if (!local) {
            LogError << "Cannot read Chrome DevToolsActivePort. Enable chrome://inspect/#remote-debugging";
            return false;
        }
        return client.open(*local, 60);
    }
    if (mode != MaaBrowserConnectionMode_Endpoint) {
        return false;
    }
    auto remote = endpoint;
    if (!remote.discover()) {
        LogError << "Cannot discover the browser WebSocket at the configured CDP endpoint";
        return false;
    }
    return client.open(remote);
}

const char* BrowserConfig::mode_name() const
{
    switch (mode) {
    case MaaBrowserConnectionMode_Launch:
        return "Launch";
    case MaaBrowserConnectionMode_Endpoint:
        return "Endpoint";
    default:
        return "Attach";
    }
}

MAA_CTRL_UNIT_NS_END
