#include <stddef.h>

#include <MaaFramework/MaaAPI.h>
#include <MaaToolkit/MaaToolkitAPI.h>

int main(void)
{
    MaaBrowserConnection connection = { 0 };
    connection.mode = MaaBrowserConnectionMode_Launch;
    connection.url = "https://example.org/";
    connection.executable = "__maa_missing_browser__";

    MaaToolkitBrowserPageList* pages = MaaToolkitBrowserPageListCreate();
    if (!pages || MaaToolkitBrowserPageFindAll(&connection, pages) || MaaToolkitBrowserPageListSize(pages) != 0
        || MaaToolkitBrowserPageListAt(pages, 0) != NULL) {
        return 1;
    }
    MaaToolkitBrowserPageListDestroy(pages);

    MaaController* launch = MaaBrowserControllerCreate(NULL, &connection, MaaBrowserInputMethod_Default);
    MaaController* attach = MaaBrowserControllerCreate("page", NULL, MaaBrowserInputMethod_Touch);
    if (!launch || !attach || MaaBrowserControllerCreate("", NULL, MaaBrowserInputMethod_Mouse)
        || MaaBrowserControllerCreate("page", &connection, MaaBrowserInputMethod_Mouse)
        || MaaBrowserControllerCreate("page", NULL, MaaBrowserInputMethod_Mouse | MaaBrowserInputMethod_Touch)) {
        return 1;
    }
    MaaControllerDestroy(attach);
    MaaControllerDestroy(launch);
    return 0;
}
