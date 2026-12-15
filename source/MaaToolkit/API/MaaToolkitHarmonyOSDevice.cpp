#include "MaaToolkit/HarmonyOSDevice/MaaToolkitHarmonyOSDevice.h"

#include <new>
#include <string>

#include "HarmonyOSDevice/HarmonyOSDeviceBuffer.hpp"
#include "HarmonyOSDevice/HarmonyOSDeviceFinder.h"
#include "MaaUtils/Logger.h"

namespace
{
const char* kEmptyCStr = "";

template <typename DiscoverFunc>
MaaBool run_discovery(MaaToolkitHarmonyOSDeviceList* buffer, DiscoverFunc&& discover)
{
    if (!buffer) {
        LogError << "buffer is null";
        return false;
    }

    // Clear before discovery: an exception must not leave stale devices from a
    // previous call in the caller-visible list.
    buffer->clear();
    try {
        const auto discovery = discover();
        if (!discovery.found) {
            return false;
        }
        for (const auto& device : discovery.devices) {
            buffer->append(MAA_TOOLKIT_NS::HarmonyOSDeviceBuffer(device));
        }
        return true;
    }
    catch (const std::exception& e) {
        LogError << "HarmonyOS device discovery threw" << e.what();
    }
    catch (...) {
        LogError << "HarmonyOS device discovery threw an unknown exception";
    }
    buffer->clear();
    return false;
}
} // namespace

MaaToolkitHarmonyOSDeviceList* MaaToolkitHarmonyOSDeviceListCreate()
{
    // A C API must never let bad_alloc escape: the header promises NULL.
    auto* handle = new (std::nothrow) MaaToolkitHarmonyOSDeviceList;
    if (!handle) {
        LogError << "failed to allocate a HarmonyOS device list";
    }
    return handle;
}

void MaaToolkitHarmonyOSDeviceListDestroy(MaaToolkitHarmonyOSDeviceList* handle)
{
    if (handle) {
        delete handle;
    }
}

MaaBool MaaToolkitHarmonyOSDeviceFind(MaaToolkitHarmonyOSDeviceList* buffer)
{
    return run_discovery(buffer, []() { return MAA_TOOLKIT_NS::HarmonyOSDeviceFinder::find(); });
}

MaaBool MaaToolkitHarmonyOSDeviceFindSpecified(const char* hdc_path, MaaToolkitHarmonyOSDeviceList* buffer)
{
    if (!buffer) {
        LogError << "buffer is null";
        return false;
    }
    if (!hdc_path || !*hdc_path) {
        LogError << "hdc_path is null or empty";
        buffer->clear();
        return false;
    }

    // Copy hdc_path into an owned string before clearing buffer so that passing
    // a borrowed GetHdcPath() pointer from the same list cannot use-after-free.
    std::string owned_hdc_path;
    try {
        owned_hdc_path = hdc_path;
    }
    catch (const std::exception& e) {
        LogError << "HarmonyOS device discovery threw" << e.what();
        buffer->clear();
        return false;
    }
    catch (...) {
        LogError << "HarmonyOS device discovery threw an unknown exception";
        buffer->clear();
        return false;
    }

    return run_discovery(buffer, [&owned_hdc_path]() {
        return MAA_TOOLKIT_NS::HarmonyOSDeviceFinder::find_specified(MAA_NS::path(owned_hdc_path));
    });
}

MaaSize MaaToolkitHarmonyOSDeviceListSize(const MaaToolkitHarmonyOSDeviceList* list)
{
    if (!list) {
        LogError << "list is null";
        return 0;
    }

    return list->size();
}

const MaaToolkitHarmonyOSDevice* MaaToolkitHarmonyOSDeviceListAt(const MaaToolkitHarmonyOSDeviceList* list, MaaSize index)
{
    if (!list) {
        LogError << "list is null";
        return nullptr;
    }
    if (index >= list->size()) {
        LogError << "out of range" << VAR(index) << VAR(list->size());
        return nullptr;
    }

    return &list->at(index);
}

const char* MaaToolkitHarmonyOSDeviceGetName(const MaaToolkitHarmonyOSDevice* device)
{
    if (!device) {
        LogError << "device is null";
        return kEmptyCStr;
    }

    return device->name().c_str();
}

const char* MaaToolkitHarmonyOSDeviceGetHdcPath(const MaaToolkitHarmonyOSDevice* device)
{
    if (!device) {
        LogError << "device is null";
        return kEmptyCStr;
    }

    return device->hdc_path().c_str();
}

const char* MaaToolkitHarmonyOSDeviceGetHdcSerial(const MaaToolkitHarmonyOSDevice* device)
{
    if (!device) {
        LogError << "device is null";
        return kEmptyCStr;
    }

    return device->hdc_serial().c_str();
}

MaaHarmonyOSScreencapMethod MaaToolkitHarmonyOSDeviceGetScreencapMethods(const MaaToolkitHarmonyOSDevice* device)
{
    if (!device) {
        LogError << "device is null";
        return MaaHarmonyOSScreencapMethod_None;
    }

    return device->screencap_methods();
}

MaaHarmonyOSInputMethod MaaToolkitHarmonyOSDeviceGetInputMethods(const MaaToolkitHarmonyOSDevice* device)
{
    if (!device) {
        LogError << "device is null";
        return MaaHarmonyOSInputMethod_None;
    }

    return device->input_methods();
}

const char* MaaToolkitHarmonyOSDeviceGetConfig(const MaaToolkitHarmonyOSDevice* device)
{
    if (!device) {
        LogError << "device is null";
        return kEmptyCStr;
    }

    return device->config().c_str();
}
