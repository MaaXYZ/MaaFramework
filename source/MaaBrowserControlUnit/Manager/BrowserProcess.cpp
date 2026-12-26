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
        return { };
    }
    for (const auto* name : { "google-chrome", "chromium", "chromium-browser", "microsoft-edge" }) {
        if (auto candidate = boost::process::search_path(name); !candidate.empty()) {
            return candidate;
        }
    }
#endif
    return { };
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
        to_osstring("--disable-background-mode"),
        to_osstring("--remote-debugging-port=0"),
        to_osstring("--user-data-dir=") + profile.native(),
    };
    if (config.width) {
        args.emplace_back(to_osstring(std::format("--window-size={},{}", config.width, config.height)));
    }
    if (config.headless) {
        args.emplace_back(to_osstring("--headless"));
        args.emplace_back(to_osstring("--no-startup-window"));
    }
    else {
        // With remote debugging, --no-startup-window keeps Chrome alive after the last window closes.
        args.emplace_back(to_osstring("about:blank"));
    }

    std::error_code ec;
    closing_ = false;
    child_ = boost::process::child(executable, args, boost::process::std_err > boost::process::null, ec);
    if (ec) {
        LogError << "Cannot start browser" << VAR(executable) << VAR(ec.message());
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
    if (!running()) {
        std::error_code wait_ec;
        child_.wait(wait_ec);
        int exit_code = wait_ec ? -1 : child_.exit_code();
#ifndef _WIN32
        std::error_code lock_ec;
        auto lock_target = std::filesystem::read_symlink(profile / "SingletonLock", lock_ec);
        if (!lock_ec && !lock_target.empty()) {
            LogError << "Browser exited before publishing a debugging port. Check that the profile is not in use" << VAR(profile)
                     << VAR(exit_code) << VAR(lock_target);
            return false;
        }
#endif
        LogError << "Browser exited before publishing a debugging port. Check that the profile is not in use" << VAR(profile)
                 << VAR(exit_code);
        return false;
    }
    LogError << "Browser did not publish a debugging port before timeout" << VAR(profile);
    return false;
}

bool BrowserProcess::open(CdpClient& client, int timeout)
{
    if (!running() || !client.open(endpoint_, timeout)) {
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

bool BrowserProcess::create_page(const BrowserConfig& config, CdpClient& client, std::string& target_id, bool close_startup_blank)
{
    const auto startup_id = close_startup_blank ? client.startup_blank_page() : std::string { };
    // The returned ID remains unambiguous even if the profile restores other tabs.
    auto page = client.call("Target.createTarget", { { "url", config.url } });
    target_id = page ? page->get("targetId", "") : "";
    if (target_id.empty()) {
        return false;
    }
    if (!startup_id.empty()) {
        client.call("Target.closeTarget", { { "targetId", startup_id } });
    }
    return true;
}

bool BrowserProcess::connect(const BrowserConfig& config, std::unique_ptr<CdpClient>& client, std::string& target_id)
{
    if (running()) {
        client = std::make_unique<CdpClient>();
        if (open(*client)) {
            if (!target_id.empty() && client->has_web_page(target_id)) {
                return true;
            }
            if (create_page(config, *client, target_id, false)) {
                return true;
            }
            client.reset();
            return false;
        }
        client.reset();
        stop();
    }
    endpoint_ = { };
    target_id.clear();
    client = std::make_unique<CdpClient>();
    try {
        if (!start(config) || !open(*client)) {
            client.reset();
            stop();
            return false;
        }
    }
    catch (const std::system_error&) {
        LogError << "Cannot initialize the browser process";
        client.reset();
        stop();
        return false;
    }
    if (!create_page(config, *client, target_id, !config.headless)) {
        client.reset();
        stop();
        return false;
    }
    return true;
}

void BrowserProcess::close_if_idle()
{
    if (!running() || !endpoint_.port) {
        return;
    }
    CdpClient probe;
    if (!open(probe, 1)) {
        return;
    }
    auto has_page = probe.has_any_page();
    if (has_page.has_value() && !*has_page) {
        closing_ = true;
        probe.call("Browser.close");
    }
}

void BrowserProcess::stop()
{
    if (!running()) {
        return;
    }

    // Allow Chrome to flush the persistent profile before exiting.
    CdpClient client;
    if (!closing_ && endpoint_.port && open(client)) {
        closing_ = true;
        client.call("Browser.close");
    }
    if (closing_) {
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
    closing_ = false;
}

MAA_CTRL_UNIT_NS_END
