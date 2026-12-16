#pragma once

#include "SessionSupport.h"

namespace maa::toolkit::child_session
{
struct Startup
{
    static constexpr DWORD version = 0x4D435303;
    static constexpr DWORD max_size = 4096;
    DWORD protocol = version;
    DWORD size = 0;
};

inline bool send_bytes(HANDLE pipe, const void* data, DWORD size)
{
    DWORD written = 0;
    return WriteFile(pipe, data, size, &written, nullptr) && written == size;
}

inline bool receive_bytes(HANDLE pipe, void* data, DWORD size)
{
    DWORD read = 0;
    return ReadFile(pipe, data, size, &read, nullptr) && read == size;
}
} // namespace maa::toolkit::child_session
