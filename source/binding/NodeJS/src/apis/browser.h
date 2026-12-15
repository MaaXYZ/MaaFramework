#pragma once

#include <memory>

#include "controller.h"

#ifdef MAA_JS_WITH_TOOLKIT
#include <MaaToolkit/MaaToolkitAPI.h>
#endif

using BrowserPage = std::tuple<std::string, std::string, std::string>;

// The async worker must own the strings and must not access JS objects.
struct BrowserConnectionParam
{
    explicit BrowserConnectionParam(maajs::ObjectType options)
        : mode(integer(options["mode"].AsValue()))
        , user_data_dir(text(options["user_data_dir"].AsValue()))
        , endpoint(text(options["endpoint"].AsValue()))
        , url(text(options["url"].AsValue()))
        , executable(text(options["executable"].AsValue()))
        , headless(maajs::JSConvert<maajs::OptionalParam<bool>>::from_value(options["headless"].AsValue()).value_or(false))
        , width(integer(options["width"].AsValue()))
        , height(integer(options["height"].AsValue()))
    {
    }

    MaaBrowserConnection native() const
    {
        return { mode, user_data_dir.c_str(), endpoint.c_str(), url.c_str(), executable.c_str(), headless, width, height };
    }

#ifdef MAA_JS_WITH_TOOLKIT
    std::optional<std::vector<BrowserPage>> find_pages() const
    {
        std::unique_ptr<MaaToolkitBrowserPageList, decltype(&MaaToolkitBrowserPageListDestroy)> list(
            MaaToolkitBrowserPageListCreate(),
            MaaToolkitBrowserPageListDestroy);
        auto connection = native();
        if (!list || !MaaToolkitBrowserPageFindAll(&connection, list.get())) {
            return std::nullopt;
        }
        std::vector<BrowserPage> pages;
        const auto size = MaaToolkitBrowserPageListSize(list.get());
        pages.reserve(size);
        for (MaaSize i = 0; i < size; ++i) {
            const auto* page = MaaToolkitBrowserPageListAt(list.get(), i);
            pages.emplace_back(
                MaaToolkitBrowserPageGetTargetId(page),
                MaaToolkitBrowserPageGetTitle(page),
                MaaToolkitBrowserPageGetUrl(page));
        }
        return pages;
    }
#endif

private:
    static std::string text(maajs::ValueType value)
    {
        auto result = maajs::JSConvert<maajs::OptionalParam<std::string>>::from_value(value).value_or("");
        if (result.find('\0') != std::string::npos) {
            throw maajs::MaaError { "Browser connection contains a NUL character" };
        }
        return result;
    }

    static int32_t integer(maajs::ValueType value)
    {
        if (value.IsUndefined()) {
            return 0;
        }
        auto result = maajs::JSConvert<int32_t>::from_value(value);
        if (value.ToString().Utf8Value() != std::to_string(result)) {
            throw maajs::MaaError { "Expected a 32-bit integer in browser connection" };
        }
        return result;
    }

    MaaBrowserConnectionMode mode;
    std::string user_data_dir;
    std::string endpoint;
    std::string url;
    std::string executable;
    bool headless;
    int32_t width;
    int32_t height;
};
