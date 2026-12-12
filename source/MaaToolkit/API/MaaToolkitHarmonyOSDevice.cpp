#include "MaaToolkit/HarmonyOSDevice/MaaToolkitHarmonyOSDevice.h"

#include "HarmonyOSDevice/HarmonyOSDeviceBuffer.hpp"
#include "HarmonyOSDevice/HarmonyOSDeviceFinder.h"
#include <new>

#include "MaaUtils/Logger.h"

namespace
{
bool append_discovery(MaaToolkitHarmonyOSDeviceList* buffer, MAA_TOOLKIT_NS::HarmonyOSDeviceFinder::Discovery discovery)
{
    buffer->clear();
    if (!discovery.found) {
        return false;
    }
    for (const auto& device : discovery.devices) {
        buffer->append(MAA_TOOLKIT_NS::HarmonyOSDeviceBuffer(device));
    }
    return true;
}

const char* kEmptyCStr = "";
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
    if (!buffer) {
        LogError << "buffer is null";
        return false;
    }

    // Clear before discovery: a filesystem/Boost exception must not leave stale
    // devices from a previous call in the caller-visible list.
    buffer->clear();
    try {
        return append_discovery(buffer, MAA_TOOLKIT_NS::HarmonyOSDeviceFinder::find());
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

    buffer->clear();
    try {
        return append_discovery(buffer, MAA_TOOLKIT_NS::HarmonyOSDeviceFinder::find_specified(MAA_NS::path(hdc_path)));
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
