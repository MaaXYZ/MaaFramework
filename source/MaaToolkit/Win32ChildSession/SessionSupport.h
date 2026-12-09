#pragma once

#ifdef _WIN32

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "MaaUtils/Logger.h"
#include "MaaUtils/SafeWindows.hpp"
#include <ole2.h>
#include <oleauto.h>
#include <wrl/client.h>

namespace maa::toolkit::child_session
{
using Microsoft::WRL::ComPtr;

[[nodiscard]] inline bool check_win32(BOOL success, const char* operation)
{
    if (!success) {
        const DWORD error = GetLastError();
        LogError << operation << VAR(error);
    }
    return success != FALSE;
}

[[nodiscard]] inline bool check_hr(HRESULT result, const char* operation)
{
    if (FAILED(result)) {
        LogError << operation << VAR(result);
        return false;
    }
    return true;
}

struct CloseHandleDeleter
{
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};

using Handle = std::unique_ptr<void, CloseHandleDeleter>;

struct FreeLocal
{
    void operator()(void* ptr) const { LocalFree(ptr); }
};

using LocalMemory = std::unique_ptr<void, FreeLocal>;

class Variant : public VARIANT
{
public:
    Variant() { VariantInit(this); }

    explicit Variant(const wchar_t* str)
        : Variant()
    {
        vt = VT_BSTR;
        bstrVal = SysAllocString(str);
        if (!bstrVal) {
            throw std::bad_alloc();
        }
    }

    explicit Variant(long value)
        : Variant()
    {
        vt = VT_I4;
        lVal = value;
    }

    explicit Variant(bool value)
        : Variant()
    {
        vt = VT_BOOL;
        boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    }

    ~Variant() { VariantClear(this); }

    Variant(const Variant&) = delete;
    Variant& operator=(const Variant&) = delete;
};

// Services the RDP ActiveX apartment while waiting for session and Provider state changes.
bool pump(HANDLE stop, DWORD timeout);
std::filesystem::path provider_path();
} // namespace maa::toolkit::child_session

#endif
