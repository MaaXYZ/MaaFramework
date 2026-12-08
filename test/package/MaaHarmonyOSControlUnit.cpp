#include <MaaControlUnit/MaaControlUnitAPI.h>

using namespace MAA_CTRL_UNIT_NS;

int main()
{
    // Destroying a null handle must be safe.
    MaaHarmonyOSControlUnitDestroy(nullptr);

    auto* handle = MaaHarmonyOSControlUnitCreate(
        "hdc",
        "offline-test-device",
        MaaHarmonyOSScreencapMethod_Default,
        MaaHarmonyOSInputMethod_Default,
        "{}",
        "");
    if (handle == nullptr) {
        return 1;
    }

    bool ok = true;

    // Cross-library RTTI must see the same object through the base API, and the
    // unit must expose the Shell capability it is documented to provide.
    MaaControlUnitHandle base = handle;
    ok = ok && dynamic_cast<HarmonyOSControlUnitAPI*>(base) == handle;
    ok = ok && dynamic_cast<ShellableUnit*>(base) != nullptr;

    // The handle is not connected until connect() succeeds, and constructing it
    // must not contact the device.
    ok = ok && !handle->connected();

    const json::object info = handle->get_info();
    ok = ok && info.contains("type");
    ok = ok && info.at("type").as_string() == "harmonyos";

    MaaHarmonyOSControlUnitDestroy(handle);
    return ok ? 0 : 1;
}
