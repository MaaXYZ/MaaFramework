#pragma once

#include "MaaFramework/MaaDef.h"

// Private bridge between MaaToolkit and the optional browser backend.
using MaaBrowserPageCallback = void (*)(const char* target_id, const char* title, const char* url, void* arg);

extern "C" MAA_CONTROL_UNIT_API MaaBool
    MaaBrowserControlUnitFindPages(const MaaBrowserConnection* connection, MaaBrowserPageCallback callback, void* arg);
