// IWYU pragma: private, include <MaaToolkit/MaaToolkitAPI.h>

#pragma once

#include "../MaaToolkitDef.h"

#ifdef __cplusplus
extern "C"
{
#endif

    MAA_TOOLKIT_API MaaToolkitBrowserPageList* MaaToolkitBrowserPageListCreate();
    MAA_TOOLKIT_API void MaaToolkitBrowserPageListDestroy(MaaToolkitBrowserPageList* list);

    /** Replace the list with HTTP(S) tabs from Attach (NULL by default) or Endpoint. May prompt for browser approval. */
    MAA_TOOLKIT_API MaaBool MaaToolkitBrowserPageFindAll(const MaaBrowserConnection* connection, /*out*/ MaaToolkitBrowserPageList* list);

    MAA_TOOLKIT_API MaaSize MaaToolkitBrowserPageListSize(const MaaToolkitBrowserPageList* list);
    /** Pages and their strings remain valid until the next FindAll or destruction of the list. */
    MAA_TOOLKIT_API const MaaToolkitBrowserPage* MaaToolkitBrowserPageListAt(const MaaToolkitBrowserPageList* list, MaaSize index);

    MAA_TOOLKIT_API const char* MaaToolkitBrowserPageGetTargetId(const MaaToolkitBrowserPage* page);
    MAA_TOOLKIT_API const char* MaaToolkitBrowserPageGetTitle(const MaaToolkitBrowserPage* page);
    MAA_TOOLKIT_API const char* MaaToolkitBrowserPageGetUrl(const MaaToolkitBrowserPage* page);

#ifdef __cplusplus
}
#endif
