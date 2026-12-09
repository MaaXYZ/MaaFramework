// Offline Pipeline contract regression for the HarmonyOS (HDC) control unit.
//
// The test drives the public MaaFramework C API against the native fake HDC
// sandbox ("pipeline" scenario): real MaaTasker tasks, real recognition on a
// synthetic frame, real 720p coordinate scaling, and no device or ONNX model.
//
// The sandbox renders a 1128x2444 black frame with a white block at
// [508, 1166, 112, 112]. ControllerAgent scales the frame to a 720x1560 target,
// so the block lands at [324, 744, 72, 72] and its center (360, 780) must map
// back to the physical center (564, 1222) before reaching hdc.

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <MaaControlUnit/MaaControlUnitAPI.h>
#include <MaaFramework/MaaAPI.h>
#include <meojson/json.hpp>

#include "MaaUtils/Encoding.h"
#include "MaaUtils/Platform.h"
#include "TestUtils.h"

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <csignal>
#include <sys/types.h>
#include <unistd.h>
#endif

using namespace std::chrono_literals;
using Call = std::vector<std::string>;

namespace
{

constexpr int kRawWidth = 1128;
constexpr int kRawHeight = 2444;
constexpr int kTargetWidth = 720;
constexpr int kTargetHeight = 1560;
constexpr int kBlockX = 508;
constexpr int kBlockY = 1166;
constexpr int kBlockSize = 112;
constexpr int kDotOffset = (kBlockSize - 25) / 2 + 1; // 44: keeps the template non-constant
constexpr int kDotSize = 25;
constexpr int kTargetBlockX = 324;
constexpr int kTargetBlockY = 744;
constexpr int kTargetBlockSize = 72;
constexpr int kPhysicalCenterX = 564;
constexpr int kPhysicalCenterY = 1222;

constexpr std::string_view kSerial = "fake-device";
constexpr std::string_view kTemplateName = "t17_pipeline_target";
constexpr std::string_view kCustomActionName = "t17_pipeline_custom";

bool g_custom_invoked = false;

MaaBool MAA_CALL custom_action_callback(MaaContext*, MaaTaskId, const char*, const char*, const char*, MaaRecoId, const MaaRect*, void*)
{
    g_custom_invoked = true;
    return true;
}

std::string environment(const char* name)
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

long long current_process_id()
{
#ifdef _WIN32
    return static_cast<long long>(_getpid());
#else
    return static_cast<long long>(::getpid());
#endif
}

std::string json_quote(std::string_view text)
{
    std::string out = "\"";
    for (const char ch : text) {
        switch (ch) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += ch;
            break;
        }
    }
    out += '"';
    return out;
}

struct StringBufferDeleter
{
    void operator()(MaaStringBuffer* handle) const { MaaStringBufferDestroy(handle); }
};

struct ImageBufferDeleter
{
    void operator()(MaaImageBuffer* handle) const { MaaImageBufferDestroy(handle); }
};

struct RectDeleter
{
    void operator()(MaaRect* handle) const { MaaRectDestroy(handle); }
};

using StringBufferPtr = std::unique_ptr<MaaStringBuffer, StringBufferDeleter>;
using ImageBufferPtr = std::unique_ptr<MaaImageBuffer, ImageBufferDeleter>;
using RectPtr = std::unique_ptr<MaaRect, RectDeleter>;

std::string string_from(const MaaStringBuffer* buffer)
{
    if (buffer == nullptr) {
        return { };
    }
    const char* data = MaaStringBufferGet(buffer);
    const MaaSize size = MaaStringBufferSize(buffer);
    if (data == nullptr || size == 0) {
        return { };
    }
    return std::string(data, size);
}

class Fixture
{
public:
    Fixture(std::filesystem::path fake, std::string scenario)
        : fake_(std::move(fake))
        , scenario_(std::move(scenario))
        , root_(MAA_NS::path(environment("MAA_FAKE_HDC_ROOT")))
    {
        safe_root_ = !root_.empty() && root_.is_absolute() && root_.filename() == MAA_NS::path(scenario_)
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
        std::filesystem::create_directories(root_ / "logs", error);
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

    std::filesystem::path logs() const { return root_ / "logs"; }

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

private:
    std::filesystem::path fake_;
    std::string scenario_;
    std::filesystem::path root_;
    bool safe_root_ = false;
    bool valid_ = false;
};

bool shell_command(const Call& call, std::string_view command)
{
    return call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3] == command;
}

size_t count_shell(const std::vector<Call>& calls, std::string_view command)
{
    return static_cast<size_t>(std::ranges::count_if(calls, [&](const Call& call) { return shell_command(call, command); }));
}

size_t count_commands(const std::vector<Call>& calls, std::string_view prefix)
{
    size_t count = 0;
    for (const auto& call : calls) {
        if (call.size() == 4 && call[0] == "-t" && call[2] == "shell" && call[3].starts_with(prefix)) {
            ++count;
        }
    }
    return count;
}

size_t count_dump_layout(const std::vector<Call>& calls)
{
    return count_commands(calls, "uitest dumpLayout -p ");
}

size_t count_monitor(const std::vector<Call>& calls)
{
    return count_shell(calls, "cat");
}

size_t count_input_commands(const std::vector<Call>& calls)
{
    return count_commands(calls, "uitest uiInput ");
}

size_t count_capture_commands(const std::vector<Call>& calls)
{
    return count_commands(calls, "snapshot_display -f ") + count_commands(calls, "uitest screenCap -p ");
}

// Windows CI occasionally needs more than 2 s to start the fake hdc child and
// flush its argv log under load; the test-level CTest timeout still caps this.
bool wait_for_monitor_count(const Fixture& fixture, size_t expected, std::chrono::milliseconds timeout = 5s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (count_monitor(fixture.calls()) >= expected) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return count_monitor(fixture.calls()) >= expected;
}

std::optional<long long> read_monitor_pid(const Fixture& fixture)
{
    std::ifstream input(fixture.root() / "monitor.pid", std::ios::binary);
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

std::optional<long long> wait_for_monitor_pid(const Fixture& fixture, std::chrono::milliseconds timeout = 5s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto pid = read_monitor_pid(fixture);
        if (pid) {
            return pid;
        }
        std::this_thread::sleep_for(10ms);
    }
    return read_monitor_pid(fixture);
}

bool process_alive(long long pid)
{
    if (pid <= 0) {
        return false;
    }
#ifdef _WIN32
    HANDLE handle = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return false;
    }
    DWORD exit_code = 0;
    const bool alive = ::GetExitCodeProcess(handle, &exit_code) != 0 && exit_code == STILL_ACTIVE;
    ::CloseHandle(handle);
    return alive;
#else
    if (::kill(static_cast<pid_t>(pid), 0) == 0) {
        return true;
    }
    return errno == EPERM;
#endif
}

bool wait_for_process_exit(long long pid, std::chrono::milliseconds timeout = 2s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (!process_alive(pid)) {
            return true;
        }
        std::this_thread::sleep_for(10ms);
    }
    return !process_alive(pid);
}

bool terminate_process(long long pid)
{
    if (pid <= 0) {
        return false;
    }
#ifdef _WIN32
    HANDLE handle = ::OpenProcess(PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (handle == nullptr) {
        return false;
    }
    const bool terminated = ::TerminateProcess(handle, 1) != 0;
    ::CloseHandle(handle);
    return terminated;
#else
    return ::kill(static_cast<pid_t>(pid), SIGKILL) == 0;
#endif
}

struct NodeRecord
{
    std::string name;
    bool completed = false;
    bool reco_have = false;
    bool hit = false;
    cv::Rect box { };
    bool action_have = false;
    std::string action;
    bool action_success = false;
    std::string action_detail;
};

struct TaskRun
{
    MaaTaskId id = MaaInvalidId;
    MaaStatus status = MaaStatus_Invalid;
    std::vector<NodeRecord> nodes;
};

NodeRecord collect_node(MaaTasker* tasker, MaaNodeId node_id)
{
    NodeRecord record;

    StringBufferPtr name(MaaStringBufferCreate());
    MaaRecoId reco_id = MaaInvalidId;
    MaaActId action_id = MaaInvalidId;
    MaaBool completed = false;
    if (!name || !MaaTaskerGetNodeDetail(tasker, node_id, name.get(), &reco_id, &action_id, &completed)) {
        return record;
    }
    record.name = string_from(name.get());
    record.completed = completed != 0;

    if (reco_id != MaaInvalidId) {
        StringBufferPtr reco_name(MaaStringBufferCreate());
        StringBufferPtr algorithm(MaaStringBufferCreate());
        StringBufferPtr detail(MaaStringBufferCreate());
        ImageBufferPtr image(MaaImageBufferCreate());
        RectPtr box(MaaRectCreate());
        MaaBool hit = false;
        if (reco_name && algorithm && detail && image && box
            && MaaTaskerGetRecognitionDetail(
                tasker,
                reco_id,
                reco_name.get(),
                algorithm.get(),
                &hit,
                box.get(),
                detail.get(),
                image.get(),
                nullptr)) {
            record.reco_have = true;
            record.hit = hit != 0;
            if (record.hit) {
                record.box = { MaaRectGetX(box.get()), MaaRectGetY(box.get()), MaaRectGetW(box.get()), MaaRectGetH(box.get()) };
            }
        }
    }

    if (action_id != MaaInvalidId) {
        StringBufferPtr action_name(MaaStringBufferCreate());
        StringBufferPtr action(MaaStringBufferCreate());
        StringBufferPtr detail(MaaStringBufferCreate());
        RectPtr box(MaaRectCreate());
        MaaBool success = false;
        if (action_name && action && detail && box
            && MaaTaskerGetActionDetail(tasker, action_id, action_name.get(), action.get(), box.get(), &success, detail.get())) {
            record.action_have = true;
            record.action = string_from(action.get());
            record.action_success = success != 0;
            record.action_detail = string_from(detail.get());
        }
    }

    return record;
}

TaskRun run_task(MaaTasker* tasker, std::string_view entry)
{
    TaskRun run;
    run.id = MaaTaskerPostTask(tasker, std::string(entry).c_str(), "{}");
    HARMONYOS_CHECK(run.id != MaaInvalidId);
    if (run.id == MaaInvalidId) {
        return run;
    }
    run.status = MaaTaskerWait(tasker, run.id);

    MaaSize count = 0;
    MaaStatus status = MaaStatus_Invalid;
    if (!MaaTaskerGetTaskDetail(tasker, run.id, nullptr, nullptr, &count, &status)) {
        HARMONYOS_CHECK(false);
        return run;
    }
    if (count == 0) {
        return run;
    }

    std::vector<MaaNodeId> node_ids(count, MaaInvalidId);
    MaaSize size = count;
    if (!MaaTaskerGetTaskDetail(tasker, run.id, nullptr, node_ids.data(), &size, &status)) {
        HARMONYOS_CHECK(false);
        return run;
    }
    node_ids.resize(size);
    for (const MaaNodeId node_id : node_ids) {
        run.nodes.emplace_back(collect_node(tasker, node_id));
    }
    return run;
}

const NodeRecord* find_node(const TaskRun& run, std::string_view name)
{
    for (const auto& node : run.nodes) {
        if (node.name == name) {
            return &node;
        }
    }
    return nullptr;
}

bool action_detail_string(const NodeRecord& node, std::string_view key, std::string& output)
{
    const auto parsed = json::parse(node.action_detail);
    if (!parsed || !parsed->is_object()) {
        return false;
    }
    const auto* value = parsed->find_value(std::string(key));
    if (!value || !value->is_string()) {
        return false;
    }
    output = value->as_string();
    return true;
}

bool device_is_empty(const Fixture& fixture)
{
    std::error_code error;
    const auto iter = std::filesystem::directory_iterator(fixture.device(), error);
    return !error && iter == std::filesystem::directory_iterator();
}

std::optional<std::vector<std::string>> host_temp_leftovers()
{
    std::vector<std::string> leftovers;
    const std::string prefix = "maa_hdc_" + std::to_string(static_cast<long long>(current_process_id())) + "_";
    std::error_code error;
    const auto directory = std::filesystem::temp_directory_path(error);
    if (error) {
        return std::nullopt;
    }

    std::filesystem::directory_iterator it(directory, error);
    if (error) {
        return std::nullopt;
    }
    const std::filesystem::directory_iterator end;
    while (it != end) {
        const std::string filename = it->path().filename().string();
        if (filename.starts_with(prefix)) {
            leftovers.emplace_back(it->path().string());
        }
        it.increment(error);
        if (error) {
            return std::nullopt;
        }
    }
    return leftovers;
}

bool register_target_template(MaaResource* resource)
{
    cv::Mat physical(kRawHeight, kRawWidth, CV_8UC3, cv::Scalar(0, 0, 0));
    cv::rectangle(physical, cv::Rect(kBlockX, kBlockY, kBlockSize, kBlockSize), cv::Scalar(255, 255, 255), cv::FILLED);
    cv::rectangle(physical, cv::Rect(kBlockX + kDotOffset, kBlockY + kDotOffset, kDotSize, kDotSize), cv::Scalar(0, 0, 0), cv::FILLED);

    // ControllerAgent resizes the raw frame to the 720x1560 target with
    // cv::INTER_AREA, so crop the template from the same ideal transformation.
    cv::Mat target;
    cv::resize(physical, target, cv::Size(kTargetWidth, kTargetHeight), 0, 0, cv::INTER_AREA);
    const cv::Mat templ = target(cv::Rect(kTargetBlockX, kTargetBlockY, kTargetBlockSize, kTargetBlockSize)).clone();

    ImageBufferPtr image(MaaImageBufferCreate());
    if (!image || !MaaImageBufferSetRawData(image.get(), templ.data, templ.cols, templ.rows, templ.type())) {
        return false;
    }
    return MaaResourceOverrideImage(resource, std::string(kTemplateName).c_str(), image.get()) != 0;
}

std::string pipeline_override_json(const std::filesystem::path& fake)
{
    std::string json = R"json(
{
  "T17PipelineClick": {
    "recognition": "TemplateMatch",
    "template": "t17_pipeline_target",
    "threshold": 0.8,
    "action": "Click",
    "target": [360, 780, 1, 1],
    "target_method": "Center"
  },
  "T17DoNothing": {
    "recognition": "DirectHit",
    "action": "DoNothing"
  },
  "T17LongPress": {
    "recognition": "DirectHit",
    "action": "LongPress",
    "target": [360, 780, 1, 1],
    "target_method": "Center",
    "duration": 1500
  },
  "T17LongPressKey": {
    "recognition": "DirectHit",
    "action": "LongPressKey",
    "key": 4,
    "duration": 1500
  },
  "T17Swipe": {
    "recognition": "DirectHit",
    "action": "Swipe",
    "begin": [360, 1150],
    "end": [360, 450],
    "duration": 400
  },
  "T17ClickKey": {
    "recognition": "DirectHit",
    "action": "ClickKey",
    "key": 4
  },
  "T17InputText": {
    "recognition": "DirectHit",
    "action": "InputText",
    "input_text": "maa17ok"
  },
  "T17StartApp": {
    "recognition": "DirectHit",
    "action": "StartApp",
    "package": "com.example.app"
  },
  "T17StopApp": {
    "recognition": "DirectHit",
    "action": "StopApp",
    "package": "com.example.app"
  },
  "T17Shell": {
    "recognition": "DirectHit",
    "action": "Shell",
    "cmd": "echo hello",
    "shell_timeout": 5000
  },
  "T17Screencap": {
    "recognition": "DirectHit",
    "action": "Screencap",
    "filename": "t17_offline_capture",
    "format": "png"
  },
  "T17Command": {
    "recognition": "DirectHit",
    "action": "Command",
    "exec": )json";
    json += json_quote(MAA_NS::path_to_utf8_string(fake));
    json += R"json(,
    "args": ["list", "targets"]
  },
  "T17Custom": {
    "recognition": "DirectHit",
    "action": "Custom",
    "custom_action": "t17_pipeline_custom"
  },
  "T17StopTask": {
    "recognition": "DirectHit",
    "action": "StopTask",
    "next": ["T17StopTaskAfter"]
  },
  "T17StopTaskAfter": {
    "recognition": "DirectHit",
    "action": "Click",
    "target": [360, 780, 1, 1],
    "target_method": "Center"
  },
  "T17NegLiveness": {
    "recognition": "TemplateMatch",
    "template": "t17_pipeline_target",
    "threshold": 0.8,
    "action": "Screencap",
    "filename": "t17_neg_liveness",
    "format": "png"
  },
  "T17FinalLiveness": {
    "recognition": "TemplateMatch",
    "template": "t17_pipeline_target",
    "threshold": 0.8,
    "action": "Screencap",
    "filename": "t17_final_liveness",
    "format": "png"
  },
  "T17NegSwipeHover": {
    "recognition": "DirectHit",
    "action": "Swipe",
    "begin": [360, 1150],
    "end": [360, 450],
    "duration": 400,
    "only_hover": true,
    "on_error": ["T17NegLiveness"]
  },
  "T17NegMultiSwipe": {
    "recognition": "DirectHit",
    "action": "MultiSwipe",
    "swipes": [
      {"begin": [360, 1150], "end": [360, 450]}
    ],
    "on_error": ["T17NegLiveness"]
  },
  "T17NegTouchDown": {
    "recognition": "DirectHit",
    "action": "TouchDown",
    "target": [360, 780, 1, 1],
    "on_error": ["T17NegLiveness"]
  },
  "T17NegTouchMove": {
    "recognition": "DirectHit",
    "action": "TouchMove",
    "target": [360, 780, 1, 1],
    "on_error": ["T17NegLiveness"]
  },
  "T17NegTouchUp": {
    "recognition": "DirectHit",
    "action": "TouchUp",
    "on_error": ["T17NegLiveness"]
  },
  "T17NegKeyDown": {
    "recognition": "DirectHit",
    "action": "KeyDown",
    "key": 4,
    "on_error": ["T17NegLiveness"]
  },
  "T17NegKeyUp": {
    "recognition": "DirectHit",
    "action": "KeyUp",
    "key": 4,
    "on_error": ["T17NegLiveness"]
  },
  "T17NegScroll": {
    "recognition": "DirectHit",
    "action": "Scroll",
    "target": [360, 780, 1, 1],
    "dy": 120,
    "on_error": ["T17NegLiveness"]
  },
  "T17NegBindTarget": {
    "recognition": "DirectHit",
    "action": "BindTarget",
    "win32": {"window_regex": "^$"},
    "on_error": ["T17NegLiveness"]
  },
  "T17NegUnmappedKey": {
    "recognition": "DirectHit",
    "action": "ClickKey",
    "key": 99999,
    "on_error": ["T17NegLiveness"]
  }
}
)json";
    return json;
}

struct Context
{
    Fixture& fixture;
    MaaController* controller = nullptr;
    MaaResource* resource = nullptr;
    MaaTasker* tasker = nullptr;
    size_t dump_layout_after_connect = 0;
    size_t monitor_after_connect = 0;
    std::optional<long long> monitor_pid;
};

bool setup_context(Context& ctx)
{
    Fixture& fixture = ctx.fixture;

    MaaLoggingLevel stdout_level = MaaLoggingLevel_Error;
    HARMONYOS_CHECK(MaaGlobalSetOption(MaaGlobalOption_StdoutLevel, &stdout_level, sizeof(stdout_level)));

    const std::string log_dir = MAA_NS::path_to_utf8_string(fixture.logs());
    HARMONYOS_CHECK(
        MaaGlobalSetOption(MaaGlobalOption_LogDir, const_cast<char*>(log_dir.c_str()), static_cast<MaaOptionValueSize>(log_dir.size())));

    const std::string hdc_path = MAA_NS::path_to_utf8_string(fixture.fake());
    ctx.controller = MaaHarmonyOSControllerCreate(
        hdc_path.c_str(),
        std::string(kSerial).c_str(),
        MaaHarmonyOSScreencapMethod_Default,
        MaaHarmonyOSInputMethod_Default,
        "{}",
        "");
    HARMONYOS_CHECK(ctx.controller != nullptr);
    if (!ctx.controller) {
        return false;
    }

    const MaaCtrlId connection = MaaControllerPostConnection(ctx.controller);
    HARMONYOS_CHECK(connection != MaaInvalidId);
    HARMONYOS_CHECK(MaaControllerWait(ctx.controller, connection) == MaaStatus_Succeeded);
    HARMONYOS_CHECK(MaaControllerConnected(ctx.controller));
    HARMONYOS_CHECK(wait_for_monitor_count(fixture, 1));
    ctx.monitor_pid = wait_for_monitor_pid(fixture);

    ctx.dump_layout_after_connect = count_dump_layout(fixture.calls());
    ctx.monitor_after_connect = count_monitor(fixture.calls());
    // connect() resolves the physical size with exactly one dumpLayout and one
    // device-side monitor process; later tasks must not repeat either.
    HARMONYOS_CHECK(ctx.dump_layout_after_connect == 1);
    HARMONYOS_CHECK(ctx.monitor_after_connect == 1);

    ctx.resource = MaaResourceCreate();
    HARMONYOS_CHECK(ctx.resource != nullptr);
    if (!ctx.resource) {
        return false;
    }
    HARMONYOS_CHECK(
        MaaResourceRegisterCustomAction(ctx.resource, std::string(kCustomActionName).c_str(), &custom_action_callback, nullptr));
    HARMONYOS_CHECK(register_target_template(ctx.resource));

    const std::string pipelines = pipeline_override_json(fixture.fake());
    HARMONYOS_CHECK(MaaResourceOverridePipeline(ctx.resource, pipelines.c_str()));

    ctx.tasker = MaaTaskerCreate();
    HARMONYOS_CHECK(ctx.tasker != nullptr);
    if (!ctx.tasker) {
        return false;
    }
    HARMONYOS_CHECK(MaaTaskerBindResource(ctx.tasker, ctx.resource));
    HARMONYOS_CHECK(MaaTaskerBindController(ctx.tasker, ctx.controller));
    HARMONYOS_CHECK(MaaTaskerInited(ctx.tasker));
    return harmonyos_test_failures == 0;
}

bool check_sequential_tasks(Context& ctx)
{
    Fixture& fixture = ctx.fixture;

    for (int index = 0; index < 2; ++index) {
        const TaskRun run = run_task(ctx.tasker, "T17PipelineClick");
        const NodeRecord* node = find_node(run, "T17PipelineClick");
        HARMONYOS_CHECK(run.status == MaaStatus_Succeeded);
        HARMONYOS_CHECK(node != nullptr);
        if (!node) {
            return false;
        }
        HARMONYOS_CHECK(node->completed);
        HARMONYOS_CHECK(node->reco_have && node->hit);
        // The synthetic block must be found at its scaled position; a correct
        // box proves the raw 1128x2444 frame was really scaled to 720x1560.
        HARMONYOS_CHECK(std::abs(node->box.x - kTargetBlockX) <= 2);
        HARMONYOS_CHECK(std::abs(node->box.y - kTargetBlockY) <= 2);
        HARMONYOS_CHECK(std::abs(node->box.width - kTargetBlockSize) <= 2);
        HARMONYOS_CHECK(std::abs(node->box.height - kTargetBlockSize) <= 2);
        HARMONYOS_CHECK(node->action_have && node->action == "Click" && node->action_success);

        // Tasker::post_inactive runs between sequential tasks; the session and
        // the cached physical size must survive it (P1 regression).
        HARMONYOS_CHECK(MaaControllerConnected(ctx.controller));
        HARMONYOS_CHECK(MaaTaskerInited(ctx.tasker));

        // One click per task, at the inverse-scaled physical center.
        HARMONYOS_CHECK(
            count_commands(
                fixture.calls(),
                "uitest uiInput click " + std::to_string(kPhysicalCenterX) + " " + std::to_string(kPhysicalCenterY))
            == static_cast<size_t>(index + 1));
        HARMONYOS_CHECK(count_input_commands(fixture.calls()) == static_cast<size_t>(index + 1));
    }

    ImageBufferPtr image(MaaImageBufferCreate());
    HARMONYOS_CHECK(image != nullptr && MaaControllerCachedImage(ctx.controller, image.get()));
    HARMONYOS_CHECK(image && MaaImageBufferWidth(image.get()) == kTargetWidth && MaaImageBufferHeight(image.get()) == kTargetHeight);

    int32_t raw_width = 0;
    int32_t raw_height = 0;
    HARMONYOS_CHECK(MaaControllerGetResolution(ctx.controller, &raw_width, &raw_height));
    HARMONYOS_CHECK(raw_width == kRawWidth && raw_height == kRawHeight);

    HARMONYOS_CHECK(count_dump_layout(fixture.calls()) == ctx.dump_layout_after_connect);
    HARMONYOS_CHECK(count_monitor(fixture.calls()) == ctx.monitor_after_connect);
    // The connect-time monitor must still be alive, not just recorded once.
    HARMONYOS_CHECK(ctx.monitor_pid.has_value());
    if (ctx.monitor_pid) {
        HARMONYOS_CHECK(process_alive(*ctx.monitor_pid));
    }
    return harmonyos_test_failures == 0;
}

const NodeRecord* expect_success_node(const TaskRun& run, std::string_view entry, std::string_view action)
{
    const NodeRecord* node = find_node(run, entry);
    HARMONYOS_CHECK(run.status == MaaStatus_Succeeded);
    HARMONYOS_CHECK(node != nullptr);
    if (!node) {
        return nullptr;
    }
    HARMONYOS_CHECK(node->completed);
    HARMONYOS_CHECK(node->action_have && node->action_success);
    HARMONYOS_CHECK(node->action == action);
    return node;
}

bool check_supported_actions(Context& ctx)
{
    Fixture& fixture = ctx.fixture;
    const auto calls = [&]() {
        return fixture.calls();
    };

    {
        const size_t before = count_input_commands(calls());
        const TaskRun run = run_task(ctx.tasker, "T17DoNothing");
        expect_success_node(run, "T17DoNothing", "DoNothing");
        HARMONYOS_CHECK(count_input_commands(calls()) == before);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17LongPress");
        expect_success_node(run, "T17LongPress", "LongPress");
        // No independent down/up primitive: the framework degrades the action to
        // a plain click, so the physical center is clicked once more.
        HARMONYOS_CHECK(count_commands(calls(), "uitest uiInput click 564 1222") == 3);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17LongPressKey");
        expect_success_node(run, "T17LongPressKey", "LongPressKey");
        // Key 4 (Android BACK) maps to HarmonyOS keyEvent 2.
        HARMONYOS_CHECK(count_commands(calls(), "uitest uiInput keyEvent 2") == 1);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17Swipe");
        expect_success_node(run, "T17Swipe", "Swipe");
        // (360,1150) -> (564,1802), (360,450) -> (564,705); distance 1097 over
        // 400 ms rounds to velocity 2743 in the [200,40000] clamp.
        HARMONYOS_CHECK(count_commands(calls(), "uitest uiInput swipe 564 1802 564 705 2743") == 1);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17ClickKey");
        expect_success_node(run, "T17ClickKey", "ClickKey");
        HARMONYOS_CHECK(count_commands(calls(), "uitest uiInput keyEvent 2") == 2);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17InputText");
        expect_success_node(run, "T17InputText", "InputText");
        HARMONYOS_CHECK(count_commands(calls(), "uitest uiInput text 'maa17ok'") == 1);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17StartApp");
        expect_success_node(run, "T17StartApp", "StartApp");
        const auto calls_now = calls();
        HARMONYOS_CHECK(count_shell(calls_now, "bm dump -n 'com.example.app'") == 1);
        HARMONYOS_CHECK(count_shell(calls_now, "aa start -a 'com.example.app.MainAbility' -b 'com.example.app'") == 1);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17StopApp");
        expect_success_node(run, "T17StopApp", "StopApp");
        HARMONYOS_CHECK(count_shell(calls(), "aa force-stop 'com.example.app'") == 1);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17Shell");
        const NodeRecord* node = expect_success_node(run, "T17Shell", "Shell");
        std::string output;
        HARMONYOS_CHECK(node != nullptr && action_detail_string(*node, "output", output));
        HARMONYOS_CHECK(output == "hello\n");
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17Screencap");
        const NodeRecord* node = expect_success_node(run, "T17Screencap", "Screencap");
        std::string filepath;
        HARMONYOS_CHECK(node != nullptr && action_detail_string(*node, "filepath", filepath));
        std::error_code error;
        HARMONYOS_CHECK(!filepath.empty() && std::filesystem::is_regular_file(MAA_NS::path(filepath), error) && !error);
        HARMONYOS_CHECK(!filepath.empty() && std::filesystem::file_size(MAA_NS::path(filepath), error) > 0 && !error);
    }

    {
        const TaskRun run = run_task(ctx.tasker, "T17Command");
        expect_success_node(run, "T17Command", "Command");
    }

    {
        g_custom_invoked = false;
        const TaskRun run = run_task(ctx.tasker, "T17Custom");
        expect_success_node(run, "T17Custom", "Custom");
        HARMONYOS_CHECK(g_custom_invoked);
    }

    {
        // A node-internal StopTask keeps the task status Succeeded and must
        // really stop the chain; only an external MaaTaskerPostStop produces
        // MaaStatus_Cancelled (#1660).
        const size_t clicks_before = count_commands(fixture.calls(), "uitest uiInput click 564 1222");
        const TaskRun run = run_task(ctx.tasker, "T17StopTask");
        HARMONYOS_CHECK(run.status == MaaStatus_Succeeded);
        HARMONYOS_CHECK(find_node(run, "T17StopTaskAfter") == nullptr);
        HARMONYOS_CHECK(count_commands(fixture.calls(), "uitest uiInput click 564 1222") == clicks_before);
    }

    return harmonyos_test_failures == 0;
}

bool check_negative_actions(Context& ctx)
{
    Fixture& fixture = ctx.fixture;

    struct NegativeCase
    {
        const char* entry;
        const char* action;
    };

    static const NegativeCase kCases[] = {
        { "T17NegSwipeHover", "Swipe(only_hover=true)" },
        { "T17NegMultiSwipe", "MultiSwipe" },
        { "T17NegTouchDown", "TouchDown" },
        { "T17NegTouchMove", "TouchMove" },
        { "T17NegTouchUp", "TouchUp" },
        { "T17NegKeyDown", "KeyDown" },
        { "T17NegKeyUp", "KeyUp" },
        { "T17NegScroll", "Scroll" },
        { "T17NegBindTarget", "BindTarget" },
        { "T17NegUnmappedKey", "ClickKey(99999)" },
    };

    for (const auto& item : kCases) {
        const size_t inputs_before = count_input_commands(fixture.calls());
        const size_t captures_before = count_capture_commands(fixture.calls());
        const TaskRun run = run_task(ctx.tasker, item.entry);

        const NodeRecord* node = find_node(run, item.entry);
        HARMONYOS_CHECK(run.status == MaaStatus_Succeeded);
        HARMONYOS_CHECK(node != nullptr);
        if (node) {
            HARMONYOS_CHECK(node->action_have && !node->action_success);
        }
        // on_error runs a Screencap, proving the failed action left the session
        // usable inside the same task. Its TemplateMatch recognition forces a
        // fresh HDC capture, so a cached frame cannot mask capture failure.
        const NodeRecord* liveness = find_node(run, "T17NegLiveness");
        HARMONYOS_CHECK(liveness != nullptr && liveness->action_success);
        HARMONYOS_CHECK(count_capture_commands(fixture.calls()) > captures_before);
        // Unsupported actions must never fabricate an HDC input command.
        HARMONYOS_CHECK(count_input_commands(fixture.calls()) == inputs_before);
        HARMONYOS_CHECK(MaaControllerConnected(ctx.controller));
        if (harmonyos_test_failures != 0) {
            std::cerr << "negative case failed: " << item.action << '\n';
        }
    }

    // The public relative-move API has no RelativeMovableUnit on HarmonyOS.
    {
        const size_t inputs_before = count_input_commands(fixture.calls());
        const MaaCtrlId move = MaaControllerPostRelativeMove(ctx.controller, 5, -3);
        HARMONYOS_CHECK(move != MaaInvalidId);
        HARMONYOS_CHECK(MaaControllerWait(ctx.controller, move) == MaaStatus_Failed);
        HARMONYOS_CHECK(count_input_commands(fixture.calls()) == inputs_before);
        HARMONYOS_CHECK(MaaControllerConnected(ctx.controller));
    }

    // Post-negative liveness: one more screenshot task must still succeed.
    {
        const size_t captures_before = count_capture_commands(fixture.calls());
        const TaskRun run = run_task(ctx.tasker, "T17FinalLiveness");
        const NodeRecord* node = expect_success_node(run, "T17FinalLiveness", "Screencap");
        HARMONYOS_CHECK(count_capture_commands(fixture.calls()) > captures_before);
        std::string filepath;
        HARMONYOS_CHECK(node != nullptr && action_detail_string(*node, "filepath", filepath));
        std::error_code error;
        HARMONYOS_CHECK(!filepath.empty() && std::filesystem::is_regular_file(MAA_NS::path(filepath), error) && !error);
    }

    return harmonyos_test_failures == 0;
}

bool check_session_integrity(Context& ctx)
{
    Fixture& fixture = ctx.fixture;

    HARMONYOS_CHECK(MaaControllerConnected(ctx.controller));
    HARMONYOS_CHECK(MaaTaskerInited(ctx.tasker));
    // The whole run must reuse the connect-time dumpLayout and monitor process.
    HARMONYOS_CHECK(count_dump_layout(fixture.calls()) == ctx.dump_layout_after_connect);
    HARMONYOS_CHECK(count_monitor(fixture.calls()) == ctx.monitor_after_connect);

    HARMONYOS_CHECK(ctx.monitor_pid.has_value());
    MaaTaskerDestroy(ctx.tasker);
    ctx.tasker = nullptr;
    MaaResourceDestroy(ctx.resource);
    ctx.resource = nullptr;
    MaaControllerDestroy(ctx.controller);
    ctx.controller = nullptr;

    if (ctx.monitor_pid) {
        const bool exited = wait_for_process_exit(*ctx.monitor_pid);
        if (!exited) {
            // Do not leave the fake monitor behind when the teardown assertion
            // fails: it would otherwise outlive the test process.
            std::cerr << "monitor process did not exit after controller destruction: pid=" << *ctx.monitor_pid << '\n';
            terminate_process(*ctx.monitor_pid);
            (void)wait_for_process_exit(*ctx.monitor_pid, 1s);
        }
        HARMONYOS_CHECK(exited);
    }

    HARMONYOS_CHECK(device_is_empty(fixture));
    const auto leftovers = host_temp_leftovers();
    // A failed enumeration must fail the check instead of looking clean.
    HARMONYOS_CHECK(leftovers.has_value());
    if (leftovers && !leftovers->empty()) {
        for (const auto& path : *leftovers) {
            std::cerr << "host temporary file leftover: " << path << '\n';
        }
        HARMONYOS_CHECK(false);
    }
    return harmonyos_test_failures == 0;
}

void destroy_context(Context& ctx)
{
    if (ctx.tasker) {
        MaaTaskerDestroy(ctx.tasker);
        ctx.tasker = nullptr;
    }
    if (ctx.resource) {
        MaaResourceDestroy(ctx.resource);
        ctx.resource = nullptr;
    }
    if (ctx.controller) {
        MaaControllerDestroy(ctx.controller);
        ctx.controller = nullptr;
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3) {
        std::cerr << "usage: MaaHarmonyOSPipelineTesting <fake-hdc> <scenario>\n";
        return 2;
    }

    const auto fake = MAA_NS::path(MAA_NS::crt_to_utf8(argv[1]));
    const std::string scenario = argv[2];
    Fixture fixture(fake, scenario);
    if (!fixture.valid()) {
        return 1;
    }

    Context ctx { .fixture = fixture };
    const bool setup_ok = setup_context(ctx);
    if (!setup_ok) {
        destroy_context(ctx);
        return 1;
    }

    const bool sequential_ok = check_sequential_tasks(ctx);
    const bool supported_ok = sequential_ok && check_supported_actions(ctx);
    const bool negative_ok = supported_ok && check_negative_actions(ctx);
    const bool integrity_ok = negative_ok && check_session_integrity(ctx);
    destroy_context(ctx);

    if (harmonyos_test_failures == 0 && integrity_ok) {
        std::cout << scenario << " passed\n";
        return 0;
    }
    std::cerr << "pipeline checks failed: " << harmonyos_test_failures << '\n';
    return 1;
}
