#pragma once

#include <cstdint>
#include <string>

#include <meojson/json.hpp>

#include "MaaControlUnit/MaaControlUnitDef.h"

MAA_CTRL_UNIT_NS_BEGIN

struct BindTargetParam
{
    struct Win32
    {
        std::string method = "Window";
        std::string class_regex;
        std::string window_regex;

        MEO_TOJSON(method, class_regex, window_regex);
    } win32;

    int32_t bind_timeout = 20000;

    MEO_TOJSON(win32, bind_timeout);
};

MAA_CTRL_UNIT_NS_END
