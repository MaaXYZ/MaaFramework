#include <MaaFramework/MaaAPI.h>
#include <MaaPlugin/MaaCustomControllerPlugin.h>

#include <cstdint>
#include <memory>
#include <string>

namespace
{
struct Device
{
    std::string config;
    uint8_t frame[2][2][3] {};
};

MaaBool request_uuid(void* arg, MaaStringBuffer* buffer)
{
    return MaaStringBufferSet(buffer, static_cast<Device*>(arg)->config.c_str());
}

MaaBool screencap(void* arg, MaaImageBuffer* buffer)
{
    return MaaImageBufferSetRawData(buffer, static_cast<Device*>(arg)->frame, 2, 2, 16 /* CV_8UC3 */);
}

MaaBool click(int32_t x, int32_t y, void* arg)
{
    if (x < 0 || x >= 2 || y < 0 || y >= 2) {
        return false;
    }
    static_cast<Device*>(arg)->frame[y][x][0] = 255;
    return true;
}

void release(void* arg)
{
    delete static_cast<Device*>(arg);
}
} // namespace

uint32_t GetApiVersion(void)
{
#ifdef TEST_INCOMPATIBLE_ABI
    return MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION + 1;
#else
    return MAA_CUSTOM_CONTROLLER_PLUGIN_API_VERSION;
#endif
}

MaaController* CreateCustomController(const char* config_json)
{
    auto device = std::make_unique<Device>();
    device->config = config_json;
    if (device->config == R"({"reject":true})") {
        return nullptr;
    }

    MaaCustomControllerCallbacks callbacks {};
    callbacks.connect = [](void*) -> MaaBool {
        return true;
    };
    callbacks.request_uuid = request_uuid;
    callbacks.get_features = [](void*) -> MaaControllerFeature {
        return MaaControllerFeature_None;
    };
    callbacks.screencap = screencap;
    callbacks.click = click;
    auto* controller = MaaCustomControllerCreateWithRelease(&callbacks, sizeof(callbacks), device.get(), release);
    if (controller) {
        device.release();
    }
    return controller;
}
