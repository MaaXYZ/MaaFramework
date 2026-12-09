#ifdef _WIN32

#include "ProviderLaunch.h"

#include <array>
#include <sddl.h>

#include "MaaUtils/Logger.h"

namespace maa::toolkit::child_session
{
namespace
{
constexpr size_t descriptor_limit = 4096;

std::wstring launch_id()
{
    GUID id {};
    check_hr(CoCreateGuid(&id), "Create Provider launch ID");
    wchar_t text[39] {};
    if (!StringFromGUID2(id, text, ARRAYSIZE(text))) {
        throw std::runtime_error("Could not format Provider launch ID");
    }
    return text;
}

Handle create_pipe(const std::wstring& path, const std::wstring& sid)
{
    // The scheduled Provider runs at normal integrity even if the calling UI is elevated.
    const auto dacl = L"D:P(A;;GA;;;" + sid + L")S:(ML;;NW;;;ME)";
    PSECURITY_DESCRIPTOR security = nullptr;
    check_win32(
        ConvertStringSecurityDescriptorToSecurityDescriptorW(dacl.c_str(), SDDL_REVISION_1, &security, nullptr),
        "Set Provider pipe permissions");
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
    check_win32(pipe != INVALID_HANDLE_VALUE, "Create Provider pipe");
    return Handle(pipe);
}

class PipeOperation
{
public:
    explicit PipeOperation(HANDLE pipe)
        : pipe_(pipe)
        , event_(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
        check_win32(event_ != nullptr, "Create pipe event");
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

    void wait(BOOL completed, HANDLE stop, const ChildDesktop& desktop)
    {
        if (completed) {
            return;
        }
        if (GetLastError() != ERROR_IO_PENDING) {
            check_win32(FALSE, "Provider pipe operation");
        }
        pending_ = true;
        const auto deadline = GetTickCount64() + 30000;
        while (GetTickCount64() < deadline && pump(stop, 50) && desktop.connected()) {
            if (WaitForSingleObject(event_.get(), 0) != WAIT_OBJECT_0) {
                continue;
            }
            DWORD bytes = 0;
            check_win32(GetOverlappedResult(pipe_, &io_, &bytes, FALSE), "Provider pipe completion");
            pending_ = false;
            return;
        }
        throw std::runtime_error("Provider readiness timed out or RDP disconnected");
    }

    OVERLAPPED* get() { return &io_; }

private:
    HANDLE pipe_;
    Handle event_;
    OVERLAPPED io_ {};
    bool pending_ = false;
};

Handle verify_client(HANDLE pipe, const std::filesystem::path& executable, DWORD expected_session)
{
    ULONG pid = 0;
    ULONG child = 0;
    check_win32(GetNamedPipeClientProcessId(pipe, &pid), "Provider process ID");
    check_win32(GetNamedPipeClientSessionId(pipe, &child), "Provider session ID");
    if (child != expected_session) {
        throw std::runtime_error("Provider connected from a different Windows session");
    }
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
    check_win32(process != nullptr, "Open Provider process");
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    check_win32(QueryFullProcessImageNameW(process.get(), 0, path.data(), &size), "Provider executable path");
    path.resize(size);
    std::error_code ec;
    if (!std::filesystem::equivalent(executable, path, ec)) {
        throw std::runtime_error("Provider pipe client is not the bundled executable");
    }
    return process;
}
} // namespace

std::filesystem::path provider_path()
{
    static const wchar_t module_anchor = 0;
    HMODULE module = nullptr;
    check_win32(
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, &module_anchor, &module),
        "Locate MaaToolkit");
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        throw std::runtime_error("MaaToolkit module path unavailable");
    }
    path.resize(length);
    auto executable = std::filesystem::path(path).parent_path() / L"MaaControllerProvider.exe";
    if (!executable.is_absolute() || !std::filesystem::is_regular_file(executable)) {
        throw std::runtime_error("MaaControllerProvider.exe is missing from the MaaToolkit directory");
    }
    return executable;
}

void ProviderLaunch::schedule(const std::filesystem::path& provider, const ChildDesktop& desktop, const std::wstring& arguments)
{
    LogFunc;
    ComPtr<ITaskService> service;
    check_hr(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service)), "Create Task Scheduler");
    Variant empty;
    check_hr(service->Connect(empty, empty, empty, empty), "Connect to Task Scheduler");
    check_hr(service->GetFolder(Variant(L"\\").bstrVal, &folder_), "Get tasks folder");
    ComPtr<ITaskDefinition> task;
    check_hr(service->NewTask(0, &task), "Create Provider task definition");
    ComPtr<IPrincipal> principal;
    check_hr(task->get_Principal(&principal), "Get Provider principal");
    Variant user(desktop.user_sid().c_str());
    check_hr(principal->put_UserId(user.bstrVal), "Set Provider account");
    check_hr(principal->put_LogonType(TASK_LOGON_INTERACTIVE_TOKEN), "Set interactive logon");
    check_hr(principal->put_RunLevel(TASK_RUNLEVEL_LUA), "Set non-elevated run level");
    ComPtr<ITaskSettings> settings;
    check_hr(task->get_Settings(&settings), "Get Provider task settings");
    check_hr(settings->put_DisallowStartIfOnBatteries(VARIANT_FALSE), "Allow Provider start on battery");
    check_hr(settings->put_StopIfGoingOnBatteries(VARIANT_FALSE), "Allow Provider on battery");
    check_hr(settings->put_ExecutionTimeLimit(Variant(L"PT0S").bstrVal), "Set Provider time limit");

    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> exec;
    check_hr(task->get_Actions(&actions), "Get Provider actions");
    check_hr(actions->Create(TASK_ACTION_EXEC, &action), "Create executable action");
    check_hr(action.As(&exec), "Get executable action");
    check_hr(exec->put_Path(Variant(provider.c_str()).bstrVal), "Set Provider path");
    check_hr(exec->put_WorkingDirectory(Variant(provider.parent_path().c_str()).bstrVal), "Set Provider working directory");
    check_hr(exec->put_Arguments(Variant(arguments.c_str()).bstrVal), "Set Provider arguments");

    ComPtr<IRegisteredTask> registered;
    check_hr(
        folder_->RegisterTaskDefinition(
            Variant(task_name_.c_str()).bstrVal,
            task.Get(),
            TASK_CREATE,
            user,
            empty,
            TASK_LOGON_INTERACTIVE_TOKEN,
            empty,
            &registered),
        "Register Provider task");
    registered_ = true;
    desktop.verify_session();
    check_hr(
        registered->RunEx(empty, TASK_RUN_USE_SESSION_ID, static_cast<LONG>(desktop.session_id()), nullptr, &running_),
        "Launch Provider");
}

std::string ProviderLaunch::start(const std::filesystem::path& provider, const ChildDesktop& desktop, HANDLE stop)
{
    task_name_ = L"MaaControllerProvider-" + launch_id();
    const auto name = L"\\\\.\\pipe\\" + task_name_;
    pipe_ = create_pipe(name, desktop.user_sid());
    schedule(provider, desktop, L"--ready-pipe " + name + L" " + std::to_wstring(desktop.session_id()));
    LogInfo << "Waiting for child-session Provider";

    PipeOperation connect(pipe_.get());
    const BOOL completed = ConnectNamedPipe(pipe_.get(), connect.get());
    if (!completed && GetLastError() != ERROR_PIPE_CONNECTED) {
        connect.wait(completed, stop, desktop);
    }
    process_ = verify_client(pipe_.get(), provider, desktop.session_id());

    std::array<char, descriptor_limit> descriptor {};
    PipeOperation read(pipe_.get());
    read.wait(ReadFile(pipe_.get(), descriptor.data(), static_cast<DWORD>(descriptor.size()), nullptr, read.get()), stop, desktop);
    DWORD bytes = 0;
    check_win32(GetOverlappedResult(pipe_.get(), read.get(), &bytes, FALSE), "Read Provider descriptor");
    if (!bytes || bytes > descriptor.size()) {
        throw std::runtime_error("Incomplete Provider descriptor");
    }
    desktop.verify_session();
    remove_task();
    ready_ = true;
    return { descriptor.data(), bytes };
}

void ProviderLaunch::remove_task()
{
    if (!registered_) {
        return;
    }
    check_hr(folder_->DeleteTask(Variant(task_name_.c_str()).bstrVal, 0), "Delete Provider task registration");
    registered_ = false;
}

ProviderLaunch::~ProviderLaunch()
{
    pipe_.reset();
    // Closing the private pipe also works if the Toolkit process exits unexpectedly.
    if (running_ && !ready_) {
        running_->Stop();
    }
    try {
        // Keep the RDP apartment alive until the verified Provider has released its held inputs.
        if (ready_) {
            while (pump(process_.get(), 100)) {
            }
        }
        remove_task();
    }
    catch (const std::exception& ex) {
        LogError << ex.what();
    }
}
} // namespace maa::toolkit::child_session

#endif
