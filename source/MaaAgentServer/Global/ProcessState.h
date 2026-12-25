#pragma once

#include "Common/Conf.h"

MAA_AGENT_SERVER_NS_BEGIN

// 本模块是否正在经历 Windows DLL_PROCESS_DETACH（进程退出或 FreeLibrary 卸载）。
// 非 Windows 平台始终返回 false。
bool is_dll_detaching() noexcept;

// Windows: 递增本 DLL 引用计数，防止工作线程或 libzmq 后台线程运行期间被 FreeLibrary 卸载。
// 非 Windows 返回 nullptr。
void* pin_current_module() noexcept;

// Windows: 释放由 pin_current_module() 获取的模块引用计数；非 Windows 为空操作。
void unpin_current_module(void* module) noexcept;

MAA_AGENT_SERVER_NS_END
