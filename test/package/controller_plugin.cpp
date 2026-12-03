#include <MaaFramework/MaaAPI.h>
#include <MaaPlugin/MaaCustomControllerPlugin.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace
{
std::atomic<int> release_count = 0;

struct ExtendedCallbacks
{
    MaaCustomControllerCallbacks v1 { };
    void (*future_operation)(void*) = nullptr;
};

struct Device
{
    std::string config;
    ExtendedCallbacks table;
    uint8_t frame[2][2][3] { };
};

MaaBool connect(void* arg)
{
    // A second connection still works only if the host copied the table.
    static_cast<Device*>(arg)->table.v1.connect = nullptr;
    return true;
}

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

MaaBool get_info(void*, MaaStringBuffer* buffer)
{
    auto info = R"({"release_count":)" + std::to_string(release_count.load()) + "}";
    return MaaStringBufferSet(buffer, info.c_str());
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

MaaBool CreateCustomController(const char* config_json, MaaCustomControllerPluginInstance* instance)
{
    if (!config_json || !instance || instance->callbacks || instance->callbacks_size || instance->controller_arg) {
        return false;
    }
    auto device = std::make_unique<Device>();
    device->config = config_json;
    if (device->config == R"({"reject":true})") {
        return false;
    }
    if (device->config == R"({"table":"null"})") {
        return true;
    }

    auto& callbacks = device->table.v1;
    callbacks.connect = connect;
    callbacks.request_uuid = request_uuid;
    callbacks.get_features = [](void*) -> MaaControllerFeature {
        return MaaControllerFeature_None;
    };
    callbacks.screencap = screencap;
    callbacks.click = click;
    callbacks.get_info = get_info;
    instance->callbacks = &callbacks;
    instance->callbacks_size = sizeof(callbacks);
    if (device->config == R"({"table":"short"})") {
        instance->callbacks_size = offsetof(MaaCustomControllerCallbacks, connected);
        callbacks.connected = [](void*) -> MaaBool {
            return false;
        };
    }
    else if (device->config == R"({"table":"long"})") {
        instance->callbacks_size = sizeof(device->table);
    }
    else if (device->config == R"({"table":"partial-pointer"})") {
        instance->callbacks_size = sizeof(callbacks.connect) - 1;
    }
    else if (device->config == R"({"table":"empty"})") {
        instance->callbacks_size = 0;
    }
    instance->controller_arg = device.release();
    return true;
}

void ReleaseCustomController(void* arg)
{
    std::unique_ptr<Device> device(static_cast<Device*>(arg));
    ++release_count;
    if (device && device->config == R"({"release":"throw"})") {
        throw "release failure";
    }
}
