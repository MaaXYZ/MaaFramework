#include <chrono>
#include <string>
#include <vector>

#include <MaaControlUnit/MaaControlUnitAPI.h>

#include "TestUtils.h"

namespace
{
MaaHarmonyOSControlUnitHandle create(
    const char* hdc_path = "__maa_definitely_missing_hdc__",
    const char* hdc_serial = "offline-test-device",
    MaaHarmonyOSScreencapMethod screencap_methods = MaaHarmonyOSScreencapMethod_Default,
    MaaHarmonyOSInputMethod input_methods = MaaHarmonyOSInputMethod_Default,
    const char* config = "{}",
    const char* agent_path = "")
{
    return MaaHarmonyOSControlUnitCreate(hdc_path, hdc_serial, screencap_methods, input_methods, config, agent_path);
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

void test_lifecycle_and_fail_closed_behavior()
{
    MaaHarmonyOSControlUnitDestroy(nullptr);
    HARMONYOS_CHECK(MaaHarmonyOSControlUnitGetVersion() != nullptr);
    HARMONYOS_CHECK(std::string(MaaHarmonyOSControlUnitGetVersion()) == MaaControlUnitGetVersion());

    auto* handle = create();
    HARMONYOS_CHECK(handle != nullptr);
    if (!handle) {
        return;
    }

    MaaControlUnitHandle base = handle;
    HARMONYOS_CHECK(dynamic_cast<MAA_CTRL_UNIT_NS::HarmonyOSControlUnitAPI*>(base) == handle);
    auto* shellable = dynamic_cast<MAA_CTRL_UNIT_NS::ShellableUnit*>(base);
    HARMONYOS_CHECK(shellable != nullptr);

    HARMONYOS_CHECK(!handle->connected());
    HARMONYOS_CHECK(!handle->connect());
    HARMONYOS_CHECK(!handle->connected());
    HARMONYOS_CHECK(handle->get_features() == MaaControllerFeature_None);

    std::string uuid = "unchanged";
    HARMONYOS_CHECK(!handle->request_uuid(uuid));
    HARMONYOS_CHECK(uuid == "unchanged");
    HARMONYOS_CHECK(!handle->start_app("com.example.app"));
    HARMONYOS_CHECK(!handle->stop_app("com.example.app"));

    cv::Mat image;
    HARMONYOS_CHECK(!handle->screencap(image));
    HARMONYOS_CHECK(image.empty());
    HARMONYOS_CHECK(!handle->click(1, 2));
    HARMONYOS_CHECK(!handle->swipe(1, 2, 3, 4, 100));
    HARMONYOS_CHECK(!handle->touch_down(0, 1, 2, 1));
    HARMONYOS_CHECK(!handle->touch_move(0, 3, 4, 1));
    HARMONYOS_CHECK(!handle->touch_up(0));
    HARMONYOS_CHECK(!handle->click_key(2));
    HARMONYOS_CHECK(!handle->input_text("text"));
    HARMONYOS_CHECK(!handle->key_down(2));
    HARMONYOS_CHECK(!handle->key_up(2));

    std::vector<std::string> devices { "unchanged" };
    HARMONYOS_CHECK(!handle->find_device(devices));
    HARMONYOS_CHECK(devices == std::vector<std::string> { "unchanged" });

    if (shellable) {
        std::string output = "unchanged";
        HARMONYOS_CHECK(!shellable->shell("echo test", output, std::chrono::milliseconds(1)));
        HARMONYOS_CHECK(output == "unchanged");
    }

    HARMONYOS_CHECK(handle->inactive());
    HARMONYOS_CHECK(handle->inactive());

    const auto info = handle->get_info();
    HARMONYOS_CHECK(info.contains("type") && info.at("type").as_string() == "harmonyos");
    HARMONYOS_CHECK(info.contains("hdc_path") && info.at("hdc_path").as_string() == "__maa_definitely_missing_hdc__");
    HARMONYOS_CHECK(info.contains("hdc_serial") && info.at("hdc_serial").as_string() == "offline-test-device");
    HARMONYOS_CHECK(info.contains("screencap_methods"));
    HARMONYOS_CHECK(info.contains("input_methods"));
    HARMONYOS_CHECK(info.contains("agent_path"));
    HARMONYOS_CHECK(info.contains("config") && info.at("config").is_object());
    // get_info() only exposes construction parameters.
    HARMONYOS_CHECK(!info.contains("effective_serial"));
    HARMONYOS_CHECK(!info.contains("connected"));
    HARMONYOS_CHECK(!info.contains("screencap_method"));
    HARMONYOS_CHECK(!info.contains("physical_size"));

    MaaHarmonyOSControlUnitDestroy(handle);
}
}

int main()
{
    test_invalid_arguments();
    test_lifecycle_and_fail_closed_behavior();
    return harmonyos_test_failures == 0 ? 0 : 1;
}
