#include "MaaToolkit/BrowserPage/MaaToolkitBrowserPage.h"

#include <string>
#include <vector>

#include "LibraryHolder/ControlUnit.h"

struct MaaToolkitBrowserPage
{
    std::string target_id;
    std::string title;
    std::string url;
};

struct MaaToolkitBrowserPageList
{
    std::vector<MaaToolkitBrowserPage> pages;
};

MaaToolkitBrowserPageList* MaaToolkitBrowserPageListCreate()
{
    return new MaaToolkitBrowserPageList;
}

void MaaToolkitBrowserPageListDestroy(MaaToolkitBrowserPageList* list)
{
    delete list;
}

MaaBool MaaToolkitBrowserPageFindAll(const MaaBrowserConnection* connection, MaaToolkitBrowserPageList* list)
{
    if (!list) {
        return false;
    }
    list->pages.clear();
    auto append = [](const char* id, const char* title, const char* url, void* arg) {
        static_cast<MaaToolkitBrowserPageList*>(arg)->pages.push_back({ id, title, url });
    };
    if (!MAA_NS::BrowserControlUnitLibraryHolder::find_pages(connection, append, list)) {
        list->pages.clear();
        return false;
    }
    return true;
}

MaaSize MaaToolkitBrowserPageListSize(const MaaToolkitBrowserPageList* list)
{
    return list ? list->pages.size() : 0;
}

const MaaToolkitBrowserPage* MaaToolkitBrowserPageListAt(const MaaToolkitBrowserPageList* list, MaaSize index)
{
    return list && index < list->pages.size() ? &list->pages[index] : nullptr;
}

const char* MaaToolkitBrowserPageGetTargetId(const MaaToolkitBrowserPage* page)
{
    return page ? page->target_id.c_str() : "";
}

const char* MaaToolkitBrowserPageGetTitle(const MaaToolkitBrowserPage* page)
{
    return page ? page->title.c_str() : "";
}

const char* MaaToolkitBrowserPageGetUrl(const MaaToolkitBrowserPage* page)
{
    return page ? page->url.c_str() : "";
}
