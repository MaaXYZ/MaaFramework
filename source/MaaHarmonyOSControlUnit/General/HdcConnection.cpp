#include "HdcConnection.h"

#include <exception>
#include <new>
#include <tuple>

#include "Base/HdcOutput.h"
#include "MaaUtils/Logger.h"

using namespace std::chrono_literals;

MAA_CTRL_UNIT_NS_BEGIN

namespace
{

void release_monitor_noexcept(const std::shared_ptr<MAA_NS::ChildPipeIOStream>& monitor) noexcept
{
    if (!monitor) {
        return;
    }
    try {
        std::ignore = monitor->release();
    }
    catch (const std::exception& e) {
        LogError << "failed to stop HarmonyOS monitor" << e.what();
        // ChildPipeIOStream's destructor currently calls release() again. If
        // the OS failure persists, that would terminate the host. Keep one
        // deliberately leaked owner as the last-resort fail-safe.
        auto* abandoned = new (std::nothrow) std::shared_ptr<MAA_NS::ChildPipeIOStream>(monitor);
        std::ignore = abandoned;
    }
    catch (...) {
        LogError << "failed to stop HarmonyOS monitor with unknown error";
        auto* abandoned = new (std::nothrow) std::shared_ptr<MAA_NS::ChildPipeIOStream>(monitor);
        std::ignore = abandoned;
    }
}

} // namespace

HdcConnection::HdcConnection(std::filesystem::path hdc_path, std::string requested_serial)
    : process_(std::move(hdc_path))
    , requested_serial_(std::move(requested_serial))
{
}

HdcConnection::~HdcConnection()
{
    disconnect();
}

std::vector<std::string> HdcConnection::parse_targets(std::string_view output)
{
    std::vector<std::string> targets;
    size_t begin = 0;
    while (begin <= output.size()) {
        const size_t end = output.find('\n', begin);
        const auto line = hdc_output::trim(output.substr(begin, end == std::string_view::npos ? end : end - begin));
        begin = end == std::string_view::npos ? output.size() + 1 : end + 1;
        if (line.empty() || line == "[Empty]") {
            continue;
        }
        const size_t separator = line.find_first_of(" \t");
        std::string target = line.substr(0, separator);
        if (!target.empty() && target.front() != '[') {
            targets.emplace_back(std::move(target));
        }
    }
    return targets;
}

bool HdcConnection::connect()
{
    LogFunc << VAR(requested_serial_);
    disconnect();

    std::string serial = requested_serial_;
    if (serial.empty()) {
        std::string output;
        if (!process_.run({ "list", "targets" }, 20s, output)) {
            LogError << "failed to list HarmonyOS devices";
            return false;
        }
        if (hdc_output::has_failure_marker(output)) {
            LogError << "hdc list targets returned an error" << VAR(output);
            return false;
        }
        const auto targets = parse_targets(output);
        if (targets.size() != 1) {
            LogError << "an explicit hdc serial is required when the device count is not exactly one" << VAR(targets);
            return false;
        }
        serial = targets.front();
    }

    std::string probe_output;
    if (!process_.run({ "-t", serial, "shell", "echo maa-ok" }, 20s, probe_output) || hdc_output::trim(probe_output) != "maa-ok") {
        LogError << "HarmonyOS connection probe failed" << VAR(serial) << VAR(probe_output);
        return false;
    }

    std::filesystem::path exec;
    std::shared_ptr<MAA_NS::ChildPipeIOStream> monitor;
    try {
        exec = process_.executable();
        monitor = std::make_shared<MAA_NS::ChildPipeIOStream>(exec, std::vector<std::string> { "-t", serial, "shell", "cat" });
        if (!monitor->running()) {
            LogError << "HarmonyOS monitor exited immediately" << VAR(serial);
            std::ignore = monitor->release();
            return false;
        }
    }
    catch (const std::exception& e) {
        LogError << "failed to start HarmonyOS monitor" << VAR(serial) << e.what();
        release_monitor_noexcept(monitor);
        return false;
    }
    catch (...) {
        LogError << "failed to start HarmonyOS monitor with unknown error" << VAR(serial);
        release_monitor_noexcept(monitor);
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        effective_serial_ = serial;
        monitor_ = std::move(monitor);
    }
    LogInfo << "HarmonyOS device connected" << VAR(serial);
    return true;
}

bool HdcConnection::connected() const
{
    try {
        std::lock_guard lock(mutex_);
        return monitor_ && monitor_->running();
    }
    catch (const std::exception& e) {
        LogError << "failed to query HarmonyOS monitor" << e.what();
    }
    catch (...) {
        LogError << "failed to query HarmonyOS monitor with unknown error";
    }
    return false;
}

void HdcConnection::disconnect() noexcept
{
    std::shared_ptr<MAA_NS::ChildPipeIOStream> monitor;
    {
        std::lock_guard lock(mutex_);
        monitor = std::move(monitor_);
        effective_serial_.clear();
    }
    if (monitor) {
        release_monitor_noexcept(monitor);
    }
}

std::string HdcConnection::active_serial_or_empty() const
{
    std::lock_guard lock(mutex_);
    if (effective_serial_.empty() || !monitor_) {
        LogError << "HarmonyOS device is not connected";
        return { };
    }

    bool running = false;
    try {
        running = monitor_->running();
    }
    catch (const std::exception& e) {
        LogError << "failed to query HarmonyOS monitor" << e.what();
    }
    catch (...) {
        LogError << "failed to query HarmonyOS monitor with unknown error";
    }
    // The monitor (hdc shell cat) exiting means the transport is gone even
    // though the cached serial is still there. Without this check shell() and
    // request_uuid() would spawn a fresh hdc and report success on a dead link.
    if (!running) {
        LogWarn << "HarmonyOS monitor exited unexpectedly; rejecting command while disconnected";
        return { };
    }
    return effective_serial_;
}

bool HdcConnection::run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout, std::string& output) const
{
    const std::string serial = active_serial_or_empty();
    if (serial.empty()) {
        return false;
    }

    std::vector<std::string> full_argv { "-t", serial };
    full_argv.insert(full_argv.end(), argv.begin(), argv.end());
    return process_.run(full_argv, timeout, output);
}

bool HdcConnection::run_shell(const std::string& command, std::chrono::milliseconds timeout, std::string& output) const
{
    return run({ "shell", command }, timeout, output);
}

bool HdcConnection::request_uuid(std::string& uuid) const
{
    const std::string serial = active_serial_or_empty();
    if (serial.empty()) {
        return false;
    }

    std::string output;
    const bool model_ok = run_shell("param get const.product.model", 20s, output) && !hdc_output::has_failure_marker(output);
    // The monitor can exit between the liveness check and the shell round trip.
    // Degrading to the bare serial in that case would report a successful
    // identity query while the device is gone, so fail instead.
    if (!model_ok && !connected()) {
        LogWarn << "HarmonyOS monitor exited while reading the device model";
        return false;
    }
    // A concurrent reconnect can switch the auto-selected device while the query
    // is in flight; never suffix one device's model with another device's serial.
    if (active_serial_or_empty() != serial) {
        LogWarn << "HarmonyOS active serial changed while reading the device model";
        return false;
    }
    const std::string model = model_ok ? hdc_output::trim(output) : std::string { };
    uuid = model.empty() ? serial : model + "@" + serial;
    return true;
}

bool HdcConnection::find_device(std::vector<std::string>& devices) const
{
    std::string output;
    if (!process_.run({ "list", "targets" }, 20s, output)) {
        return false;
    }
    if (hdc_output::has_failure_marker(output)) {
        LogError << "hdc list targets returned an error" << VAR(output);
        return false;
    }
    devices = parse_targets(output);
    return true;
}

MAA_CTRL_UNIT_NS_END
