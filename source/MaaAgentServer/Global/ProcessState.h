#pragma once

#include "Common/Conf.h"

MAA_AGENT_SERVER_NS_BEGIN

// 本模块是否正在经历 Windows DLL_PROCESS_DETACH（进程退出或 FreeLibrary 卸载）。
// 非 Windows 平台始终返回 false。
bool is_dll_detaching() noexcept;

MAA_AGENT_SERVER_NS_END
