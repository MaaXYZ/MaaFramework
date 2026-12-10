#include "MaaAgentClient/MaaAgentClientAPI.h"
#include "MaaFramework/MaaAPI.h"
#include "MaaToolkit/MaaToolkitAPI.h"
#include "MaaUtils/Encoding.h"
#include "MaaUtils/IOStream/BoostIO.hpp"
#include "MaaUtils/Platform.h"
#include <iostream>
#include <meojson/json.hpp>

int main()
{
    const std::string version = MaaVersion();
    if (version.empty() || MAA_NS::from_osstring(MAA_NS::to_osstring(version)) != version) {
        std::cerr << "failed to convert MaaVersion through MaaUtils\n";
        return 1;
    }

    auto value = json::parse(R"({ "package": "ok" })");
    if (!value || !value->as_object().contains("package") || value->as_object().at("package").as_string() != "ok") {
        std::cerr << "failed to parse meojson value\n";
        return 1;
    }

    // Link and basic-contract smoke for the HarmonyOS Toolkit discovery API.
    if (MaaToolkitHarmonyOSDeviceFind(nullptr)) {
        std::cerr << "HarmonyOS device discovery accepted a null list\n";
        return 1;
    }
    auto* harmonyos_devices = MaaToolkitHarmonyOSDeviceListCreate();
    if (!harmonyos_devices) {
        std::cerr << "failed to create the HarmonyOS device list\n";
        return 1;
    }
    if (MaaToolkitHarmonyOSDeviceListSize(harmonyos_devices) != 0) {
        std::cerr << "a fresh HarmonyOS device list must be empty\n";
        MaaToolkitHarmonyOSDeviceListDestroy(harmonyos_devices);
        return 1;
    }
    if (MaaToolkitHarmonyOSDeviceListAt(harmonyos_devices, 0) != nullptr) {
        std::cerr << "HarmonyOS device list index 0 of an empty list must be null\n";
        MaaToolkitHarmonyOSDeviceListDestroy(harmonyos_devices);
        return 1;
    }
    if (MaaToolkitHarmonyOSDeviceGetName(nullptr) == nullptr || MaaToolkitHarmonyOSDeviceGetHdcPath(nullptr) == nullptr
        || MaaToolkitHarmonyOSDeviceGetHdcSerial(nullptr) == nullptr || MaaToolkitHarmonyOSDeviceGetConfig(nullptr) == nullptr) {
        std::cerr << "null HarmonyOS device accessors must return an empty string\n";
        MaaToolkitHarmonyOSDeviceListDestroy(harmonyos_devices);
        return 1;
    }
    if (MaaToolkitHarmonyOSDeviceGetScreencapMethods(nullptr) != MaaHarmonyOSScreencapMethod_None
        || MaaToolkitHarmonyOSDeviceGetInputMethods(nullptr) != MaaHarmonyOSInputMethod_None) {
        std::cerr << "null HarmonyOS device method accessors must return None\n";
        MaaToolkitHarmonyOSDeviceListDestroy(harmonyos_devices);
        return 1;
    }
    MaaToolkitHarmonyOSDeviceListDestroy(harmonyos_devices);

    return 0;
}
