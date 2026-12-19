#ifdef _WIN32

#include "ProviderLaunch.h"

#include <array>
#include <chrono>
#include <format>
#include <sddl.h>

#include "MaaUtils/Logger.h"

namespace maa::toolkit::child_session
{
namespace
{
constexpr size_t descriptor_limit = 4096;

std::wstring launch_id()
{
    GUID id { };
    if (!check_hr(CoCreateGuid(&id), "Create Provider launch ID")) {
        return { };
    }
    wchar_t text[39] { };
    if (!StringFromGUID2(id, text, ARRAYSIZE(text))) {
        LogError << "Could not format Provider launch ID";
        return { };
    }
    return text;
}

std::optional<bool> process_elevated(HANDLE process)
{
    HANDLE raw = nullptr;
    if (!check_win32(OpenProcessToken(process, TOKEN_QUERY, &raw), "Open process token")) {
        return std::nullopt;
    }
    Handle token(raw);
    TOKEN_ELEVATION elevation { };
    DWORD bytes = 0;
    if (!check_win32(GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation), &bytes), "Query process elevation")) {
        return std::nullopt;
    }
    return elevation.TokenIsElevated != 0;
}

Handle create_pipe(const std::wstring& path, const std::wstring& sid, bool elevated)
{
    const auto dacl = L"D:P(A;;GA;;;" + sid + (elevated ? L")S:(ML;;NW;;;HI)" : L")S:(ML;;NW;;;ME)");
    PSECURITY_DESCRIPTOR security = nullptr;
    if (!check_win32(
            ConvertStringSecurityDescriptorToSecurityDescriptorW(dacl.c_str(), SDDL_REVISION_1, &security, nullptr),
            "Set Provider pipe permissions")) {
        return { };
    }
    LocalMemory owned_security(security);
    SECURITY_ATTRIBUTES attributes { sizeof(attributes), security, FALSE };
    HANDLE pipe = CreateNamedPipeW(
        path.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        descriptor_limit,
        descriptor_limit,
        0,
        &attributes);
    if (!check_win32(pipe != INVALID_HANDLE_VALUE, "Create Provider pipe")) {
        return { };
    }
    return Handle(pipe);
}

class PipeOperation
{
public:
    explicit PipeOperation(HANDLE pipe)
        : pipe_(pipe)
        , event_(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
        io_.hEvent = event_.get();
    }

    ~PipeOperation()
    {
        if (!pending_) {
            return;
        }
        CancelIoEx(pipe_, &io_);
        DWORD bytes = 0;
        GetOverlappedResult(pipe_, &io_, &bytes, TRUE);
    }

    bool valid() const { return check_win32(event_ != nullptr, "Create pipe event"); }

    bool wait(BOOL completed, HANDLE stop, const ChildDesktop& desktop)
    {
        if (completed) {
            return true;
        }
        if (!check_win32(GetLastError() == ERROR_IO_PENDING, "Provider pipe operation")) {
            return false;
        }
        pending_ = true;
        const auto deadline = GetTickCount64() + 30000;
        while (GetTickCount64() < deadline && pump(stop, 50) && desktop.connected()) {
            if (WaitForSingleObject(event_.get(), 0) != WAIT_OBJECT_0) {
                continue;
            }
            DWORD bytes = 0;
            if (!check_win32(GetOverlappedResult(pipe_, &io_, &bytes, FALSE), "Provider pipe completion")) {
                return false;
            }
            pending_ = false;
            return true;
        }
        LogError << "Provider readiness timed out or RDP disconnected";
        return false;
    }

    OVERLAPPED* get() { return &io_; }

private:
    HANDLE pipe_;
    Handle event_;
    OVERLAPPED io_ { };
    bool pending_ = false;
};

} // namespace

Handle ProviderLaunch::verify_client(const std::filesystem::path& executable, DWORD expected_session, bool elevated) const
{
    ULONG pid = 0;
    ULONG child = 0;
    if (!check_win32(GetNamedPipeClientProcessId(pipe_.get(), &pid), "Provider process ID")
        || !check_win32(GetNamedPipeClientSessionId(pipe_.get(), &child), "Provider session ID")) {
        return { };
    }
    if (child != expected_session) {
        LogError << "Provider connected from a different Windows session";
        return { };
    }
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | PROCESS_TERMINATE, FALSE, pid));
    if (!check_win32(process != nullptr, "Open Provider process")) {
        return { };
    }
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    if (!check_win32(QueryFullProcessImageNameW(process.get(), 0, path.data(), &size), "Provider executable path")) {
        return { };
    }
    path.resize(size);
    std::error_code ec;
    if (!std::filesystem::equivalent(executable, path, ec)) {
        LogError << "Provider pipe client is not the bundled executable";
        return { };
    }
    const auto actual = process_elevated(process.get());
    if (!actual) {
        return { };
    }
    LogInfo << "Child-session Provider" << VAR(pid) << VAR(child) << VAR(*actual);
    if (*actual != elevated) {
        LogError << "Provider elevation differs from host" << VAR(elevated) << VAR(*actual);
        return { };
    }
    return process;
}

std::filesystem::path provider_path()
{
    static const wchar_t module_anchor = 0;
    HMODULE module = nullptr;
    if (!check_win32(
            GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                &module_anchor,
                &module),
            "Locate MaaToolkit")) {
        return { };
    }
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        LogError << "MaaToolkit module path unavailable";
        return { };
    }
    path.resize(length);
    auto executable = std::filesystem::path(path).parent_path() / L"MaaControllerProvider.exe";
    std::error_code ec;
    if (!executable.is_absolute() || !std::filesystem::is_regular_file(executable, ec)) {
        LogError << "MaaControllerProvider.exe is missing from the MaaToolkit directory";
        return { };
    }
    return executable;
}

bool ProviderLaunch::schedule(
    const std::filesystem::path& provider,
    const ChildDesktop& desktop,
    const std::wstring& arguments,
    bool elevated)
{
    LogFunc;
    ComPtr<ITaskService> service;
    Variant empty;
    ComPtr<ITaskDefinition> task;
    if (!check_hr(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service)), "Create Task Scheduler")
        || !check_hr(service->Connect(empty, empty, empty, empty), "Connect to Task Scheduler")
        || !check_hr(service->GetFolder(Variant(L"\\").bstrVal, &folder_), "Get tasks folder")
        || !check_hr(service->NewTask(0, &task), "Create Provider task definition")) {
        return false;
    }

    Variant user(desktop.user_sid().c_str());
    const auto level = elevated ? TASK_RUNLEVEL_HIGHEST : TASK_RUNLEVEL_LUA;
    LogInfo << "Scheduling child-session Provider" << VAR(GetCurrentProcessId()) << VAR(elevated)
            << (elevated ? "TASK_RUNLEVEL_HIGHEST" : "TASK_RUNLEVEL_LUA");
    ComPtr<IPrincipal> principal;
    if (!check_hr(task->get_Principal(&principal), "Get Provider principal")
        || !check_hr(principal->put_UserId(user.bstrVal), "Set Provider account")
        || !check_hr(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN), "Set interactive logon")
        || !check_hr(principal->put_RunLevel(level), "Set Provider run level")) {
        return false;
    }
    ComPtr<ITaskSettings> settings;
    if (!check_hr(task->get_Settings(&settings), "Get Provider task settings")
        || !check_hr(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE), "Allow Provider start on battery")
        || !check_hr(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE), "Allow Provider on battery")
        || !check_hr(settings->put_ExecutionTimeLimit(Variant(L"PT0S").bstrVal), "Set Provider time limit")) {
        return false;
    }

    // A disabled trigger supplies an expiry without launching anything. The scheduler
    // can then remove the registration even if the host dies before DeleteTask.
    const auto expiry = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()) + std::chrono::minutes(15);
    const auto boundary = std::format(L"{:%FT%T}Z", expiry);
    ComPtr<ITriggerCollection> triggers;
    ComPtr<ITrigger> trigger;
    if (!check_hr(task->get_Triggers(&triggers), "Get Provider triggers")
        || !check_hr(triggers->Create(TASK_TRIGGER_REGISTRATION, &trigger), "Create Provider expiry trigger")
        || !check_hr(trigger->put_Enabled(VARIANT_FALSE), "Disable automatic Provider launch")
        || !check_hr(trigger->put_EndBoundary(Variant(boundary.c_str()).bstrVal), "Set Provider task expiry")
        || !check_hr(settings->put_DeleteExpiredTaskAfter(Variant(L"PT0S").bstrVal), "Delete expired Provider task")) {
        return false;
    }

    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    if (!check_hr(task->get_Actions(&actions), "Get Provider actions")
        || !check_hr(actions->Create(TASK_ACTION_EXEC, &action), "Create executable action")
        || !check_hr(action.As(&exec), "Get executable action")
        || !check_hr(exec->put_Path(Variant(provider.c_str()).bstrVal), "Set Provider path")
        || !check_hr(exec->put_WorkingDirectory(Variant(provider.parent_path().c_str()).bstrVal), "Set Provider working directory")
        || !check_hr(exec->put_Arguments(Variant(arguments.c_str()).bstrVal), "Set Provider arguments")) {
        return false;
    }

    ComPtr<IRegisteredTask> registered;
    if (!check_hr(
            folder_->RegisterTaskDefinition(
                task_name_->bstrVal,
                task.Get(),
                TASK_CREATE,
                user,
                empty,
                TASK_LOGON_INTERACTIVE_TOKEN,
                empty,
                &registered),
            "Register Provider task")) {
        return false;
    }
    registered_ = true;
    return desktop.verify_session()
           && check_hr(
               registered->RunEx(empty, TASK_RUN_USE_SESSION_ID, static_cast<LONG>(desktop.session_id()), nullptr, &running_),
               "Launch Provider");
}

std::string ProviderLaunch::start(const std::filesystem::path& provider, const ChildDesktop& desktop, HANDLE stop)
{
    const auto id = launch_id();
    if (id.empty()) {
        return { };
    }
    const auto task_name = L"MaaControllerProvider-" + id;
    task_name_.emplace(task_name.c_str());
    const auto name = L"\\\\.\\pipe\\" + task_name;
    const auto elevated = process_elevated(GetCurrentProcess());
    if (!elevated) {
        return { };
    }
    pipe_ = create_pipe(name, desktop.user_sid(), *elevated);
    if (!pipe_ || !schedule(provider, desktop, L"--ready-pipe " + name + L" " + std::to_wstring(desktop.session_id()), *elevated)) {
        return { };
    }
    LogInfo << "Waiting for child-session Provider";

    PipeOperation connect(pipe_.get());
    if (!connect.valid()) {
        return { };
    }
    const BOOL completed = ConnectNamedPipe(pipe_.get(), connect.get());
    if (!completed && GetLastError() != ERROR_PIPE_CONNECTED && !connect.wait(completed, stop, desktop)) {
        return { };
    }
    process_ = verify_client(provider, desktop.session_id(), *elevated);

    if (!process_) {
        return { };
    }

    std::array<char, descriptor_limit> descriptor { };
    PipeOperation read(pipe_.get());
    if (!read.valid()
        || !read.wait(
            ReadFile(pipe_.get(), descriptor.data(), static_cast<DWORD>(descriptor.size()), nullptr, read.get()),
            stop,
            desktop)) {
        return { };
    }
    DWORD bytes = 0;
    if (!check_win32(GetOverlappedResult(pipe_.get(), read.get(), &bytes, FALSE), "Read Provider descriptor")) {
        return { };
    }
    if (!bytes || bytes > descriptor.size()) {
        LogError << "Incomplete Provider descriptor";
        return { };
    }
    if (!desktop.verify_session() || !remove_task()) {
        return { };
    }
    return { descriptor.data(), bytes };
}

bool ProviderLaunch::remove_task()
{
    if (!registered_) {
        return true;
    }
    if (!check_hr(folder_->DeleteTask(task_name_->bstrVal, 0), "Delete Provider task registration")) {
        return false;
    }
    registered_ = false;
    return true;
}

void ProviderLaunch::stop_provider()
{
    pipe_.reset();
    if (!process_) {
        if (running_) {
            (void)check_hr(running_->Stop(), "Stop unverified Provider task");
        }
        return;
    }

    // Allow the Provider's pipe watcher to release inputs and finish its five-second shutdown.
    const auto deadline = GetTickCount64() + 6000;
    while (GetTickCount64() < deadline && pump(process_.get(), 100)) {
    }
    // WM_QUIT can end the STA pump before the process exits.
    const auto now = GetTickCount64();
    const auto remaining = now < deadline ? static_cast<DWORD>(deadline - now) : 0;
    if (WaitForSingleObject(process_.get(), remaining) != WAIT_TIMEOUT) {
        return;
    }
    LogWarn << "Stopping unresponsive child-session Provider";
    if (check_win32(TerminateProcess(process_.get(), ERROR_TIMEOUT), "Terminate Provider")
        && WaitForSingleObject(process_.get(), 2000) != WAIT_OBJECT_0) {
        LogWarn << "Provider did not exit after stop";
    }
}

ProviderLaunch::~ProviderLaunch()
{
    stop_provider();
    remove_task();
}
} // namespace maa::toolkit::child_session

#endif
