#include "BrowserProcess.h"

#include <algorithm>
#include <format>

#include "MaaUtils/Logger.h"
#include "MaaUtils/Platform.h"

MAA_CTRL_UNIT_NS_BEGIN

namespace
{
using namespace std::chrono_literals;

std::filesystem::path find_browser(const std::filesystem::path& executable)
{
    if (executable.has_parent_path()) {
        return std::filesystem::absolute(executable);
    }
    if (!executable.empty()) {
        auto found = boost::process::search_path(executable);
        if (!found.empty()) {
            return found;
        }
    }
#ifdef _WIN32
    for (const auto* suffix : { L"Google\\Chrome\\Application\\chrome.exe", L"Microsoft\\Edge\\Application\\msedge.exe" }) {
        if (!executable.empty() && executable != std::filesystem::path(suffix).filename()) {
            continue;
        }
        for (const auto* name : { L"ProgramFiles", L"ProgramFiles(x86)", L"LOCALAPPDATA" }) {
            wchar_t root[32768];
            auto length = GetEnvironmentVariableW(name, root, static_cast<DWORD>(std::size(root)));
            if (length && length < std::size(root)) {
                auto candidate = std::filesystem::path(root) / suffix;
                if (std::filesystem::is_regular_file(candidate)) {
                    return candidate;
                }
            }
        }
    }
#elif defined(__APPLE__)
    for (const auto* name : { "Google Chrome", "Chromium", "Microsoft Edge" }) {
        if (!executable.empty() && executable != name) {
            continue;
        }
        auto candidate = std::filesystem::path("/Applications") / (std::string(name) + ".app/Contents/MacOS") / name;
        if (std::filesystem::is_regular_file(candidate)) {
            return candidate;
        }
    }
#else
    if (!executable.empty()) {
        return {};
    }
    for (const auto* name : { "google-chrome", "chromium", "chromium-browser", "microsoft-edge" }) {
        if (auto candidate = boost::process::search_path(name); !candidate.empty()) {
            return candidate;
        }
    }
#endif
    return {};
}
} // namespace

BrowserProcess::~BrowserProcess()
{
    stop();
}

bool BrowserProcess::running()
{
    std::error_code ec;
    return child_.valid() && child_.running(ec);
}

bool BrowserProcess::start(const BrowserConfig& config)
{
    auto executable = find_browser(config.executable);
    if (executable.empty() || !std::filesystem::is_regular_file(executable)) {
        LogError << "Cannot find the browser executable";
        return false;
    }
    auto profile = std::filesystem::absolute(config.user_data_dir);
    auto previous = CdpEndpoint::from_profile(profile);
    std::vector<os_string> args {
        to_osstring("--no-first-run"),
        to_osstring("--no-default-browser-check"),
        to_osstring("--no-startup-window"),
        to_osstring("--disable-background-mode"),
        to_osstring("--remote-debugging-port=0"),
        to_osstring("--user-data-dir=") + profile.native(),
    };
    if (config.headless) {
        args.emplace_back(to_osstring("--headless"));
    }
    if (config.width) {
        args.emplace_back(to_osstring(std::format("--window-size={},{}", config.width, config.height)));
    }

    std::error_code ec;
    child_ = boost::process::child(executable, args, boost::process::std_err > boost::process::null, ec);
    if (ec) {
        LogError << "Cannot start browser";
        return false;
    }

    // A previous run may have left DevToolsActivePort behind. Never use its socket.
    auto deadline = std::chrono::steady_clock::now() + 15s;
    while (running() && std::chrono::steady_clock::now() < deadline) {
        auto current = CdpEndpoint::from_profile(profile);
        if (current && (!previous || current->port != previous->port || current->path != previous->path)) {
            endpoint_ = std::move(*current);
            return true;
        }
        std::this_thread::sleep_for(50ms);
    }
    LogError << "Browser did not publish a debugging port. Check that the profile is not in use";
    return false;
}

bool BrowserProcess::open(CdpClient& client)
{
    if (!running() || !client.open(endpoint_)) {
        return false;
    }
    // A profile may be in use by another Chrome. Only manage the child we started.
    auto result = client.call("SystemInfo.getProcessInfo");
    if (!result || !result->exists("processInfo") || !(*result)["processInfo"].is_array()) {
        return false;
    }
    return std::ranges::any_of((*result)["processInfo"].as_array(), [id = child_.id()](const auto& process) {
        return process.get("type", "") == "browser" && process.get("id", int64_t(-1)) == static_cast<int64_t>(id);
    });
}

bool BrowserProcess::connect(const BrowserConfig& config, CdpClient& client, std::string& target_id)
{
    if (running()) {
        return open(client);
    }
    endpoint_ = {};
    try {
        if (!start(config) || !open(client)) {
            stop();
            return false;
        }
    }
    catch (const std::system_error&) {
        LogError << "Cannot initialize the browser process";
        stop();
        return false;
    }
    // The returned ID remains unambiguous even if the profile restores other tabs.
    auto page = client.call("Target.createTarget", { { "url", config.url } });
    target_id = page ? page->get("targetId", "") : "";
    if (target_id.empty()) {
        stop();
        return false;
    }
    return true;
}

void BrowserProcess::stop()
{
    if (!running()) {
        return;
    }

    // Allow Chrome to flush the persistent profile, including after Inactive detached our session.
    CdpClient client;
    if (endpoint_.port && open(client)) {
        client.call("Browser.close");
        auto deadline = std::chrono::steady_clock::now() + 5s;
        while (running() && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(50ms);
        }
    }
    if (running()) {
        std::error_code ec;
        child_.terminate(ec);
        if (!ec) {
            child_.wait(ec);
        }
    }
}

MAA_CTRL_UNIT_NS_END
