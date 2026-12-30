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

constexpr std::chrono::milliseconds kDefaultCommandTimeout = 20s;
constexpr std::chrono::milliseconds kAutoTconnTimeout = 8s;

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

bool HdcConnection::probe_connection(const std::string& serial, std::string& probe_output, bool retry_on_empty) const
{
    const std::vector<std::string> argv { "-t", serial, "shell", "echo maa-ok" };
    const auto probe_once = [&]() {
        probe_output.clear();
        return process_.run(argv, kDefaultCommandTimeout, probe_output);
    };

    const bool ran = probe_once();
    if (ran && hdc_output::trim(probe_output) == "maa-ok") {
        return true;
    }
    if (retry_on_empty && ran && hdc_output::trim(probe_output).empty()) {
        return probe_once() && hdc_output::trim(probe_output) == "maa-ok";
    }
    return false;
}

bool HdcConnection::connect()
{
    LogFunc << VAR(requested_serial_);
    disconnect();

    std::string serial = requested_serial_;
    if (serial.empty()) {
        std::vector<std::string> targets;
        if (!find_device(targets, kDefaultCommandTimeout)) {
            LogError << "failed to list HarmonyOS devices";
            return false;
        }
        if (targets.size() != 1) {
            LogError << "an explicit hdc serial is required when the device count is not exactly one" << VAR(targets);
            return false;
        }
        serial = targets.front();
    }

    std::string probe_output;
    if (!probe_connection(serial, probe_output, /*retry_on_empty=*/false)) {
        LogWarn << "HarmonyOS connection probe failed" << VAR(serial) << VAR(probe_output);
        if (requested_serial_.empty() || !hdc_output::is_tcp_target(serial)) {
            LogError << "HarmonyOS connection failed" << VAR(serial);
            return false;
        }

        std::string tconn_output;
        const bool tconn_ran = process_.run({ "tconn", serial }, kAutoTconnTimeout, tconn_output);
        if (!tconn_ran || !hdc_output::tconn_ok(tconn_output)) {
            LogError << "HarmonyOS automatic hdc tconn failed" << VAR(serial) << VAR(tconn_ran) << VAR(tconn_output);
            return false;
        }
        LogInfo << "HarmonyOS automatic hdc tconn succeeded" << VAR(serial) << VAR(tconn_output);
        if (!probe_connection(serial, probe_output, /*retry_on_empty=*/true)) {
            LogError << "HarmonyOS connection probe failed after tconn" << VAR(serial) << VAR(probe_output);
            return false;
        }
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

std::string HdcConnection::active_serial_or_empty(bool log_when_unconnected) const
{
    std::lock_guard lock(mutex_);
    if (effective_serial_.empty() || !monitor_) {
        if (log_when_unconnected) {
            LogError << "HarmonyOS device is not connected";
        }
        else {
            LogDebug << "HarmonyOS device is not connected";
        }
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
    const std::string serial = active_serial_or_empty(false);
    if (serial.empty()) {
        return false;
    }

    std::string output;
    // Run with the serial already validated quietly above so a concurrent
    // disconnect before run() cannot emit a spurious [ERR] log from this probe.
    const bool ran = process_.run({ "-t", serial, "shell", "param get const.product.model" }, kDefaultCommandTimeout, output);
    const auto parsed_model = ran ? hdc_output::parse_model_output(output) : std::nullopt;
    // The monitor can exit between the liveness check and the shell round trip.
    // Degrading to the bare serial in that case would report a successful
    // identity query while the device is gone, so fail instead.
    if (!parsed_model && !connected()) {
        LogWarn << "HarmonyOS monitor exited while reading the device model";
        return false;
    }
    // A concurrent reconnect can switch the auto-selected device while the query
    // is in flight; never suffix one device's model with another device's serial.
    if (active_serial_or_empty(false) != serial) {
        LogWarn << "HarmonyOS active serial changed while reading the device model";
        return false;
    }
    uuid = parsed_model ? *parsed_model + "@" + serial : serial;
    return true;
}

bool HdcConnection::find_device(std::vector<std::string>& devices) const
{
    return find_device(devices, kDefaultCommandTimeout);
}

bool HdcConnection::find_device(std::vector<std::string>& devices, std::chrono::milliseconds timeout) const
{
    if (timeout <= 0ms) {
        LogWarn << "hdc list targets skipped: timeout budget exhausted";
        return false;
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::string output;
    if (!process_.run({ "list", "targets" }, timeout, output)) {
        return false;
    }

    // hdc 3.2.0f may answer the very first command of a freshly restarted server
    // with rc=0 and empty stdout; retry once within the remaining budget and
    // treat the retry result as authoritative so it cannot mask a real error.
    if (hdc_output::trim(output).empty()) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining <= 0ms) {
            LogWarn << "hdc list targets returned empty output after timeout budget expired";
            return false;
        }
        LogWarn << "hdc list targets returned empty output; retrying once" << VAR(remaining);
        output.clear();
        if (!process_.run({ "list", "targets" }, remaining, output)) {
            return false;
        }
    }

    std::vector<std::string> parsed;
    if (!hdc_output::parse_target_list(output, parsed)) {
        LogError << "hdc list targets returned an error or unrecognized output" << VAR(hdc_output::summarize_for_log(output));
        return false;
    }
    devices = std::move(parsed);
    return true;
}

bool HdcConnection::query_device_model(const std::string& serial, std::string& model, std::chrono::milliseconds timeout) const
{
    if (serial.empty() || timeout <= 0ms) {
        return false;
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    const std::vector<std::string> argv { "-t", serial, "shell", "param get const.product.model" };
    std::string output;
    if (!process_.run(argv, timeout, output)) {
        return false;
    }

    if (hdc_output::trim(output).empty()) {
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
        if (remaining <= 0ms) {
            return false;
        }
        output.clear();
        if (!process_.run(argv, remaining, output)) {
            return false;
        }
    }

    const auto parsed = hdc_output::parse_model_output(output);
    if (!parsed) {
        return false;
    }
    model = *parsed;
    return true;
}

MAA_CTRL_UNIT_NS_END
