#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include <meojson/json.hpp>

#include "MaaControlUnit/MaaControlUnitDef.h"

MAA_CTRL_UNIT_NS_BEGIN

struct BindTargetParam
{
    enum class Method
    {
        Window,
        Desktop,
    };

    std::optional<Method> method;
    std::string class_regex;
    std::string window_regex;
    int32_t bind_timeout = 20000;

    bool has_valid_selector() const
    {
        const bool has_filter = !class_regex.empty() || !window_regex.empty();
        return has_filter ? method == Method::Window : method == Method::Desktop;
    }

    json::value to_json() const
    {
        json::object win32;
        if (method) {
            win32["method"] = *method;
        }
        if (!class_regex.empty()) {
            win32["class_regex"] = class_regex;
        }
        if (!window_regex.empty()) {
            win32["window_regex"] = window_regex;
        }
        return json::object { { "win32", std::move(win32) }, { "bind_timeout", bind_timeout } };
    }
};

MAA_CTRL_UNIT_NS_END
