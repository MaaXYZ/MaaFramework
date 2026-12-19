#pragma once

#ifdef _WIN32

#include "ChildDesktop.h"
#include <taskschd.h>

namespace maa::toolkit::child_session
{
class ProviderLaunch
{
public:
    ~ProviderLaunch();
    std::string start(const std::filesystem::path& provider, const ChildDesktop& desktop, HANDLE stop);

private:
    bool schedule(const std::filesystem::path& provider, const ChildDesktop& desktop, const std::wstring& arguments, bool elevated);
    Handle verify_client(const std::filesystem::path& executable, DWORD expected_session, bool elevated) const;
    bool remove_task();
    void stop_provider();

    Handle pipe_;
    Handle process_;
    ComPtr<ITaskFolder> folder_;
    ComPtr<IRunningTask> running_;
    std::optional<Variant> task_name_;
    bool registered_ = false;
};
} // namespace maa::toolkit::child_session

#endif
