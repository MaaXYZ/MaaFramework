#include <MaaControlUnit/BrowserControlUnitAPI.h>

int main()
{
    auto* handle = MaaBrowserControlUnitCreate("offline-test-page", nullptr, MaaBrowserInputMethod_Default);
    if (!handle) {
        return 1;
    }
    MaaControlUnitHandle base = handle;
    const bool valid = dynamic_cast<MAA_CTRL_UNIT_NS::ScrollableUnit*>(base) && !handle->connected() && handle->inactive();
    MaaBrowserControlUnitDestroy(handle);
    return valid ? 0 : 1;
}
