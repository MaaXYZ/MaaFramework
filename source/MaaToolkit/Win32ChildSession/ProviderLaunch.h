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
    void schedule(const std::filesystem::path& provider, const ChildDesktop& desktop, const std::wstring& arguments);
    void remove_task();

    Handle pipe_;
    Handle process_;
    ComPtr<ITaskFolder> folder_;
    ComPtr<IRunningTask> running_;
    std::wstring task_name_;
    bool registered_ = false;
    bool ready_ = false;
};
} // namespace maa::toolkit::child_session

#endif
