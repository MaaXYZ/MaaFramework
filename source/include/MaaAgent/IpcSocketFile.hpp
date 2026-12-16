#pragma once

#include <filesystem>
#include <memory>

#include "Common/Conf.h"
#include "MaaUtils/Logger.h"
#include "MaaUtils/SafeWindows.hpp"

#ifndef IO_REPARSE_TAG_AF_UNIX
#define IO_REPARSE_TAG_AF_UNIX 0x80000023L
#endif

MAA_AGENT_NS_BEGIN

class IpcSocketFile
{
public:
    ~IpcSocketFile() { reset(); }

    void open(const std::filesystem::path& path)
    {
        reset();
        HANDLE file =
            CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, kShare, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            const auto error = GetLastError();
            LogWarn << "Failed to open IPC socket" << VAR(path) << VAR(error);
            return;
        }
        file_.reset(file);

        FILE_ATTRIBUTE_TAG_INFO info {};
        if (!GetFileInformationByHandleEx(file, FileAttributeTagInfo, &info, sizeof(info)) || info.ReparseTag != IO_REPARSE_TAG_AF_UNIX) {
            file_.reset();
            LogWarn << "Cannot verify AF_UNIX socket" << VAR(path);
            return;
        }

        delete_on_close_ = enable_delete_on_close();
        if (!delete_on_close_) {
            const auto error = GetLastError();
            LogWarn << "Will retry IPC socket cleanup on close" << VAR(path) << VAR(error);
        }
    }

    void reset()
    {
        // A temporary sharing conflict may have cleared. The path may now belong to another client.
        if (file_ && !delete_on_close_ && !enable_delete_on_close()) {
            const auto error = GetLastError();
            LogWarn << "Failed to remove IPC socket" << VAR(error);
        }
        file_.reset();
    }

private:
    bool enable_delete_on_close()
    {
        // Delete-on-close permits new connections and also runs when the host skips destructors.
        HANDLE cleanup = ReOpenFile(file_.get(), DELETE, kShare, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE);
        if (cleanup == INVALID_HANDLE_VALUE) {
            return false;
        }
        file_.reset(cleanup);
        return true;
    }

    static constexpr DWORD kShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    std::unique_ptr<void, decltype(&CloseHandle)> file_ { nullptr, &CloseHandle };
    bool delete_on_close_ = false;
};

MAA_AGENT_NS_END
