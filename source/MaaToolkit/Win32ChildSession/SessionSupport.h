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
#include <wtsapi32.h>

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

inline constexpr DWORD no_session = 0xffffffff;

// Resolve the Windows 8+ functions lazily so unsupported systems can still load MaaToolkit.
template <typename T>
T child_session_api(const char* name)
{
    auto proc = GetProcAddress(GetModuleHandleW(L"wtsapi32.dll"), name);
    if (!check_win32(proc != nullptr, name)) {
        return nullptr;
    }
    return reinterpret_cast<T>(proc);
}

inline std::optional<DWORD> child_id()
{
    DWORD child = no_session;
    static const auto get_child = child_session_api<BOOL(WINAPI*)(PULONG)>("WTSGetChildSessionId");
    if (!get_child) {
        return std::nullopt;
    }
    if (!get_child(&child)) {
        const auto error = GetLastError();
        if (error == ERROR_NOT_FOUND) {
            return no_session;
        }
        LogError << "WTSGetChildSessionId" << VAR(error);
        return std::nullopt;
    }
    return child;
}

inline HRESULT session_info(DWORD id, WTSINFOW& info, bool transitioning = false)
{
    LPWSTR buffer = nullptr;
    DWORD length = 0;
    if (!WTSQuerySessionInformationW(nullptr, id, WTSSessionInfo, &buffer, &length)) {
        const auto error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_CTX_WINSTATION_NOT_FOUND) {
            return S_FALSE;
        }
        // WTS can deny queries transiently during both sign-in and logoff.
        if (transitioning && error == ERROR_ACCESS_DENIED) {
            return E_PENDING;
        }
        LogError << "WTSSessionInfo" << VAR(error);
        return HRESULT_FROM_WIN32(error);
    }
    std::unique_ptr<WCHAR, decltype(&WTSFreeMemory)> data(buffer, &WTSFreeMemory);
    if (!data || length < sizeof(WTSINFOW)) {
        LogError << "Incomplete Windows session information";
        return E_FAIL;
    }
    info = *reinterpret_cast<WTSINFOW*>(buffer);
    return S_OK;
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
