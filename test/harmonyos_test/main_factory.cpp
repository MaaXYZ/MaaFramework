#include <string>

#include <MaaFramework/MaaAPI.h>
#include <meojson/json.hpp>

#include "TestUtils.h"

namespace
{
MaaController* create(
    const char* hdc_path = "__maa_definitely_missing_hdc__",
    const char* hdc_serial = "offline-test-device",
    MaaHarmonyOSScreencapMethod screencap_methods = MaaHarmonyOSScreencapMethod_Default,
    MaaHarmonyOSInputMethod input_methods = MaaHarmonyOSInputMethod_Default,
    const char* config = "{}",
    const char* agent_path = "")
{
    return MaaHarmonyOSControllerCreate(hdc_path, hdc_serial, screencap_methods, input_methods, config, agent_path);
}

void test_invalid_arguments()
{
    HARMONYOS_CHECK(create(nullptr) == nullptr);
    HARMONYOS_CHECK(create("hdc", nullptr) == nullptr);
    HARMONYOS_CHECK(create("hdc", "device", MaaHarmonyOSScreencapMethod_Default, MaaHarmonyOSInputMethod_Default, nullptr) == nullptr);
    HARMONYOS_CHECK(
        create("hdc", "device", MaaHarmonyOSScreencapMethod_Default, MaaHarmonyOSInputMethod_Default, "{}", nullptr) == nullptr);

    for (const char* config : { "", "{", "null", "[]", "1", "\"object\"" }) {
        HARMONYOS_CHECK(create("hdc", "device", MaaHarmonyOSScreencapMethod_Default, MaaHarmonyOSInputMethod_Default, config) == nullptr);
    }

    HARMONYOS_CHECK(create("hdc", "device", 1ULL << 63, MaaHarmonyOSInputMethod_Default) == nullptr);
    HARMONYOS_CHECK(create("hdc", "device", MaaHarmonyOSScreencapMethod_Default, 1ULL << 63) == nullptr);
}

void test_public_controller()
{
    MaaControllerDestroy(nullptr);

    auto* controller = create();
    HARMONYOS_CHECK(controller != nullptr);
    if (!controller) {
        return;
    }

    HARMONYOS_CHECK(!MaaControllerConnected(controller));
    auto connection = MaaControllerPostConnection(controller);
    HARMONYOS_CHECK(connection != MaaInvalidId);
    HARMONYOS_CHECK(MaaControllerWait(controller, connection) == MaaStatus_Failed);
    HARMONYOS_CHECK(!MaaControllerConnected(controller));

    auto* info_buffer = MaaStringBufferCreate();
    HARMONYOS_CHECK(MaaControllerGetInfo(controller, info_buffer));
    const char* info_text = MaaStringBufferGet(info_buffer);
    HARMONYOS_CHECK(info_text != nullptr);
    if (info_text) {
        auto info = json::parse(info_text);
        HARMONYOS_CHECK(info && info->is_object());
        if (info && info->is_object()) {
            const auto& object = info->as_object();
            HARMONYOS_CHECK(object.contains("type") && object.at("type").as_string() == "harmonyos");
            HARMONYOS_CHECK(object.contains("hdc_serial") && object.at("hdc_serial").as_string() == "offline-test-device");
            HARMONYOS_CHECK(!object.contains("effective_serial"));
            HARMONYOS_CHECK(!object.contains("connected"));
            HARMONYOS_CHECK(!object.contains("screencap_method"));
            HARMONYOS_CHECK(!object.contains("physical_size"));
        }
    }
    MaaStringBufferDestroy(info_buffer);

    auto* uuid_buffer = MaaStringBufferCreate();
    HARMONYOS_CHECK(!MaaControllerGetUuid(controller, uuid_buffer));
    MaaStringBufferDestroy(uuid_buffer);

    auto shell = MaaControllerPostShell(controller, "echo offline", 1);
    HARMONYOS_CHECK(shell != MaaInvalidId);
    HARMONYOS_CHECK(MaaControllerWait(controller, shell) == MaaStatus_Failed);

    auto inactive = MaaControllerPostInactive(controller);
    HARMONYOS_CHECK(inactive != MaaInvalidId);
    HARMONYOS_CHECK(MaaControllerWait(controller, inactive) == MaaStatus_Succeeded);

    MaaControllerDestroy(controller);
}
}

int main()
{
    test_invalid_arguments();
    test_public_controller();
    return harmonyos_test_failures == 0 ? 0 : 1;
}
