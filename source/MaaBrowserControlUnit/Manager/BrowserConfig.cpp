#include "BrowserConfig.h"

#include <cmath>
#include <cstdlib>

#include <ixwebsocket/IXUrlParser.h>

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
    return {};
}

bool valid_option(MaaBrowserConnectionMode mode, const std::string& key, const json::value& value)
{
    if (value.is_string() && value.as_string().find('\0') == std::string::npos) {
        if (mode == MaaBrowserConnectionMode_Endpoint) {
            return key == "endpoint";
        }
        return key == "user_data_dir" || (mode == MaaBrowserConnectionMode_Launch && (key == "executable" || key == "url"));
    }
    if (mode != MaaBrowserConnectionMode_Launch) {
        return false;
    }
    if ((key == "width" || key == "height") && value.is_number()) {
        auto size = value.as_double();
        return size >= 1 && size <= 16384 && size == std::floor(size);
    }
    return key == "headless" && value.is_boolean();
}

bool web_url(const std::string& url)
{
    std::string scheme, host, path, query;
    int port = 0;
    return ix::UrlParser::parse(url, scheme, host, path, query, port) && (scheme == "http" || scheme == "https");
}
} // namespace

std::optional<BrowserConfig> BrowserConfig::parse(MaaBrowserConnectionMode mode, const char* config)
{
    auto options = json::parse(config);
    if (!options || !options->is_object()) {
        return std::nullopt;
    }
    for (const auto& [key, value] : options->as_object()) {
        if (!valid_option(mode, key, value)) {
            return std::nullopt;
        }
    }

    BrowserConfig result;
    result.mode = mode;
    if (mode == MaaBrowserConnectionMode_Endpoint) {
        auto endpoint = CdpEndpoint::parse(options->get("endpoint", ""));
        if (!endpoint) {
            return std::nullopt;
        }
        result.endpoint = std::move(*endpoint);
        return result;
    }
    if (mode != MaaBrowserConnectionMode_Attach && mode != MaaBrowserConnectionMode_Launch) {
        return std::nullopt;
    }
    result.user_data_dir = path(options->get("user_data_dir", ""));
    if (result.user_data_dir.empty()) {
        result.user_data_dir = default_directory(mode == MaaBrowserConnectionMode_Launch);
    }
    if (mode == MaaBrowserConnectionMode_Attach) {
        return result;
    }

    result.url = options->get("url", "");
    if (!web_url(result.url) || options->exists("width") != options->exists("height")) {
        return std::nullopt;
    }
    result.executable = path(options->get("executable", ""));
    result.headless = options->get("headless", false);
    result.width = static_cast<int>(options->get("width", 0.0));
    result.height = static_cast<int>(options->get("height", 0.0));
    std::error_code ec;
    if (result.user_data_dir.empty() || std::filesystem::equivalent(result.user_data_dir, default_directory(false), ec)) {
        return std::nullopt;
    }
    return result;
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
