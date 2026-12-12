/**
 * @file MaaToolkitHarmonyOSDevice.h
 * @brief Toolkits for working with the HarmonyOS (HDC) controller.
 *
 * @copyright Copyright (c) 2026
 *
 */

// IWYU pragma: private, include <MaaToolkit/MaaToolkitAPI.h>

#pragma once

#include "../MaaToolkitDef.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief Create an empty HarmonyOS device list.
     *
     * @return The list handle, or NULL on allocation failure.
     */
    MAA_TOOLKIT_API MaaToolkitHarmonyOSDeviceList* MaaToolkitHarmonyOSDeviceListCreate();
    MAA_TOOLKIT_API void MaaToolkitHarmonyOSDeviceListDestroy(MaaToolkitHarmonyOSDeviceList* handle);

    /**
     * @brief Search the local machine for hdc executables and enumerate online devices.
     *
     * Returns false when no usable hdc executable was found or the target listing
     * failed; returns true with an empty list when hdc works but no device is online.
     * The list is cleared before enumerating, so a handle can be reused safely.
     *
     * @param buffer  The list to fill.
     */
    MAA_TOOLKIT_API MaaBool MaaToolkitHarmonyOSDeviceFind(/* out */ MaaToolkitHarmonyOSDeviceList* buffer);

    /**
     * @brief Enumerate online devices using the given hdc executable.
     *
     * @param hdc_path  Path to the hdc executable; must exist.
     * @param buffer    The list to fill.
     */
    MAA_TOOLKIT_API MaaBool MaaToolkitHarmonyOSDeviceFindSpecified(const char* hdc_path, /* out */ MaaToolkitHarmonyOSDeviceList* buffer);

    MAA_TOOLKIT_API MaaSize MaaToolkitHarmonyOSDeviceListSize(const MaaToolkitHarmonyOSDeviceList* list);
    MAA_TOOLKIT_API const MaaToolkitHarmonyOSDevice*
        MaaToolkitHarmonyOSDeviceListAt(const MaaToolkitHarmonyOSDeviceList* list, MaaSize index);

    /**
     * @brief Read a discovered device's display name ("<model> (<serial>)" or the
     *        bare serial when the model query failed).
     *
     * The returned string is borrowed from the list: it is valid only until the
     * next Find/FindSpecified call on that same list (which clears and rebuilds
     * its device buffers) or until the list is destroyed, whichever comes first.
     * The caller must not free it. The same lifetime applies to DeviceListAt, to
     * the other entries and to GetHdcPath / GetHdcSerial / GetConfig.
     */
    MAA_TOOLKIT_API const char* MaaToolkitHarmonyOSDeviceGetName(const MaaToolkitHarmonyOSDevice* device);
    MAA_TOOLKIT_API const char* MaaToolkitHarmonyOSDeviceGetHdcPath(const MaaToolkitHarmonyOSDevice* device);
    MAA_TOOLKIT_API const char* MaaToolkitHarmonyOSDeviceGetHdcSerial(const MaaToolkitHarmonyOSDevice* device);
    MAA_TOOLKIT_API MaaHarmonyOSScreencapMethod MaaToolkitHarmonyOSDeviceGetScreencapMethods(const MaaToolkitHarmonyOSDevice* device);
    MAA_TOOLKIT_API MaaHarmonyOSInputMethod MaaToolkitHarmonyOSDeviceGetInputMethods(const MaaToolkitHarmonyOSDevice* device);
    MAA_TOOLKIT_API const char* MaaToolkitHarmonyOSDeviceGetConfig(const MaaToolkitHarmonyOSDevice* device);

#ifdef __cplusplus
}
#endif
