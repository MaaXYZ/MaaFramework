#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "Base/HdcProcess.h"
#include "MaaUtils/IOStream/ChildPipeIOStream.h"

MAA_CTRL_UNIT_NS_BEGIN

class HdcConnection
{
public:
    HdcConnection(std::filesystem::path hdc_path, std::string requested_serial);
    ~HdcConnection();

    bool connect();
    bool connected() const;
    void disconnect() noexcept;

    bool run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout, std::string& output) const;
    bool run_shell(const std::string& command, std::chrono::milliseconds timeout, std::string& output) const;
    bool request_uuid(std::string& uuid) const;
    bool find_device(std::vector<std::string>& devices) const;
    bool find_device(std::vector<std::string>& devices, std::chrono::milliseconds timeout) const;
    bool query_device_model(const std::string& serial, std::string& model, std::chrono::milliseconds timeout) const;

private:
    // Returns the serial only while the monitor child process is alive; empty
    // means the caller must fail fast instead of spawning a dead hdc command.
    std::string active_serial_or_empty(bool log_when_unconnected = true) const;
    // Probes the device with a shell echo. retry_on_empty covers the hdc 3.2.0f
    // quirk where the first shell after a tconn recovery returns rc=0 with no
    // output; at most one bounded retry is performed.
    bool probe_connection(const std::string& serial, std::string& probe_output, bool retry_on_empty) const;

    HdcProcess process_;
    std::string requested_serial_;

    mutable std::mutex mutex_;
    std::string effective_serial_;
    std::shared_ptr<MAA_NS::ChildPipeIOStream> monitor_;
};

MAA_CTRL_UNIT_NS_END
