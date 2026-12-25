#include "ProcessState.h"

#ifdef _WIN32
#include <atomic>

#include "MaaUtils/SafeWindows.hpp"

namespace
{
std::atomic_bool s_dll_detaching = false;
}

MAA_AGENT_SERVER_NS_BEGIN

bool is_dll_detaching() noexcept
{
    return s_dll_detaching.load(std::memory_order_relaxed);
}

void* pin_current_module() noexcept
{
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&pin_current_module), &module)) {
        return nullptr;
    }
    return module;
}

void unpin_current_module(void* module) noexcept
{
    if (!module) {
        return;
    }
    FreeLibrary(static_cast<HMODULE>(module));
}

MAA_AGENT_SERVER_NS_END

// MSVC CRT 在 DLL_PROCESS_DETACH 时先调用 DllMain，再执行本模块的静态对象析构，
// 因此 AgentServer 单例析构时可以读到该标记。
extern "C" BOOL WINAPI DllMain(HINSTANCE /*instance*/, DWORD reason, LPVOID /*reserved*/)
{
    if (reason == DLL_PROCESS_DETACH) {
        s_dll_detaching.store(true, std::memory_order_relaxed);
    }
    return TRUE;
}

#else

MAA_AGENT_SERVER_NS_BEGIN

bool is_dll_detaching() noexcept
{
    return false;
}

void* pin_current_module() noexcept
{
    return nullptr;
}

void unpin_current_module(void* /*module*/) noexcept
{
}

MAA_AGENT_SERVER_NS_END

#endif
