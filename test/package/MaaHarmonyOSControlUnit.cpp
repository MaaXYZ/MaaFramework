#include <string>

#include <MaaControlUnit/MaaControlUnitAPI.h>

int main()
{
    MaaHarmonyOSControlUnitDestroy(nullptr);
    auto* handle = MaaHarmonyOSControlUnitCreate(
        "hdc",
        "offline-test-device",
        MaaHarmonyOSScreencapMethod_Default,
        MaaHarmonyOSInputMethod_Default,
        "{}",
        "");
    if (!handle) {
        return 1;
    }

    MaaControlUnitHandle base = handle;
    auto* harmonyos = dynamic_cast<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI*>(base);
    auto* shellable = dynamic_cast<MAA_CTRL_UNIT_NS::ShellableUnit*>(base);
    const auto info = handle->get_info();
    const bool ok =
        harmonyos == handle && shellable && !handle->connected() && info.contains("type") && info.at("type").as_string() == "harmonyos";
    MaaHarmonyOSControlUnitDestroy(handle);
    return ok ? 0 : 1;
}
