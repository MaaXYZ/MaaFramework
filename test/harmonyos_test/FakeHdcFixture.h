#pragma once

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <meojson/json.hpp>
#include <opencv2/core/types.hpp>

#include "MaaUtils/Encoding.h"
#include "MaaUtils/Platform.h"
#include "TestUtils.h"

namespace harmonyos_test
{
using Call = std::vector<std::string>;

inline std::string environment(const char* name)
{
#ifdef _WIN32
    const auto wide_name = MAA_NS::to_u16(name);
    wchar_t* buffer = nullptr;
    size_t size = 0;
    if (::_wdupenv_s(&buffer, &size, wide_name.c_str()) != 0 || buffer == nullptr) {
        return { };
    }
    std::string value = MAA_NS::from_u16(buffer);
    std::free(buffer);
    return value;
#else
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string { };
#endif
}

inline bool shell_command(const Call& call, std::string_view command)
{
    return call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3] == command;
}

inline size_t count_shell(const std::vector<Call>& calls, std::string_view command)
{
    return static_cast<size_t>(std::ranges::count_if(calls, [&](const Call& call) { return shell_command(call, command); }));
}

inline size_t count_commands(const std::vector<Call>& calls, std::string_view prefix)
{
    size_t count = 0;
    for (const auto& call : calls) {
        if (call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3].starts_with(prefix)) {
            ++count;
        }
    }
    return count;
}

class Fixture
{
public:
    Fixture(std::filesystem::path fake, std::string_view scenario)
        : fake_(std::move(fake))
        , root_(MAA_NS::path(environment("MAA_FAKE_HDC_ROOT")))
    {
        safe_root_ = !root_.empty() && root_.is_absolute() && root_.filename() == MAA_NS::path(scenario)
                     && root_.parent_path().filename() == MAA_NS::path("fake-hdc");
        HARMONYOS_CHECK(safe_root_);
        if (!safe_root_) {
            return;
        }

        std::error_code error;
        std::filesystem::remove_all(root_, error);
        HARMONYOS_CHECK(!error);
        if (error) {
            return;
        }
        std::filesystem::create_directories(root_ / "device", error);
        HARMONYOS_CHECK(!error);
        valid_ = !error;
    }

    ~Fixture()
    {
        if (!safe_root_) {
            return;
        }
        std::error_code error;
        std::filesystem::remove_all(root_, error);
        if (error) {
            std::cerr << "failed to remove fake hdc sandbox: " << error.message() << '\n';
        }
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    bool valid() const { return valid_; }

    const std::filesystem::path& fake() const { return fake_; }

    const std::filesystem::path& root() const { return root_; }

    std::filesystem::path device() const { return root_ / "device"; }

    std::filesystem::path log_path() const { return root_ / "argv.jsonl"; }

    std::vector<Call> calls() const
    {
        std::ifstream log(log_path(), std::ios::binary);
        if (!log) {
            return { };
        }
        const std::string content { std::istreambuf_iterator<char>(log), std::istreambuf_iterator<char>() };
        const size_t last_newline = content.rfind('\n');
        if (last_newline == std::string::npos) {
            return { };
        }

        std::vector<Call> result;
        size_t begin = 0;
        while (begin <= last_newline) {
            const size_t end = content.find('\n', begin);
            if (end == std::string::npos || end > last_newline) {
                break;
            }
            const std::string_view line(content.data() + begin, end - begin);
            begin = end + 1;
            if (line.empty()) {
                continue;
            }

            const auto record = json::parse(line);
            if (!record || !record->is_object()) {
                HARMONYOS_CHECK(false);
                continue;
            }
            const auto* args = record->find_value("argv");
            if (!args || !args->is_array() || !args->all<std::string>()) {
                HARMONYOS_CHECK(false);
                continue;
            }
            result.emplace_back(args->as<Call>());
        }
        return result;
    }

    size_t monitor_count() const { return count_shell(calls(), "cat"); }

    size_t dump_layout_count() const { return count_commands(calls(), "uitest dumpLayout -p "); }

    // Windows CI occasionally needs more than 2 s to start the fake hdc child and
    // flush its argv log under load; the per-case CTest timeout still caps this.
    bool wait_for_monitor_count(size_t expected, std::chrono::milliseconds timeout = std::chrono::seconds(5)) const
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            if (monitor_count() >= expected) {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return monitor_count() >= expected;
    }

    std::optional<long long> read_monitor_pid() const
    {
        std::ifstream input(root_ / "monitor.pid", std::ios::binary);
        if (!input) {
            return std::nullopt;
        }
        long long pid = 0;
        input >> pid;
        if (!input || pid <= 0) {
            return std::nullopt;
        }
        return pid;
    }

    std::optional<long long> wait_for_monitor_pid(std::chrono::milliseconds timeout, std::optional<long long> previous = std::nullopt) const
    {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        while (std::chrono::steady_clock::now() < deadline) {
            const auto pid = read_monitor_pid();
            if (pid && pid != previous) {
                return pid;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const auto pid = read_monitor_pid();
        if (pid && pid != previous) {
            return pid;
        }
        return std::nullopt;
    }

    bool device_is_empty() const
    {
        std::error_code error;
        const auto iter = std::filesystem::directory_iterator(device(), error);
        return !error && iter == std::filesystem::directory_iterator();
    }

    void write_size_control(std::string_view name, const cv::Size& size) const
    {
        std::ofstream output(root_ / MAA_NS::path(name), std::ios::binary | std::ios::trunc);
        output << size.width << 'x' << size.height;
        HARMONYOS_CHECK(output.good());
    }

    void remove_control(std::string_view name) const
    {
        std::error_code error;
        std::filesystem::remove(root_ / MAA_NS::path(name), error);
        HARMONYOS_CHECK(!error);
    }

    void write_control_flag(std::string_view name) const
    {
        std::ofstream output(root_ / MAA_NS::path(name), std::ios::binary | std::ios::trunc);
        output << '1';
        HARMONYOS_CHECK(output.good());
    }

private:
    std::filesystem::path fake_;
    std::filesystem::path root_;
    bool safe_root_ = false;
    bool valid_ = false;
};

} // namespace harmonyos_test
