/**
 * @file MaaCustomController.h
 * @author
 * @brief Custom controller API.
 *
 * @copyright Copyright (c) 2024
 *
 */

// IWYU pragma: private, include <MaaFramework/MaaAPI.h>

#pragma once

#include "../MaaDef.h"
#include "../MaaPort.h"

#define MAA_CUSTOM_CONTROLLER_ABI_VERSION 1u

#ifdef __cplusplus
extern "C"
{
#endif

    /**
     * @brief The custom controller API.
     *
     * The frozen MaaCustomControllerCreate layout has connected in the second slot and ends at get_info.
     * Versioned tables preserve the order and signatures of this prefix and append optional callbacks at the end.
     * Initialize unused slots to NULL.
     */
    struct MaaCustomControllerCallbacks
    {
        MaaBool (*connect)(void* trans_arg);
        MaaBool (*connected)(void* trans_arg);

        /// Write result to buffer.
        MaaBool (*request_uuid)(void* trans_arg, /* out */ MaaStringBuffer* buffer);
        MaaControllerFeature (*get_features)(void* trans_arg);

        MaaBool (*start_app)(const char* intent, void* trans_arg);
        MaaBool (*stop_app)(const char* intent, void* trans_arg);

        /// Write result to buffer.
        MaaBool (*screencap)(void* trans_arg, /* out */ MaaImageBuffer* buffer);

        MaaBool (*click)(int32_t x, int32_t y, void* trans_arg);

        MaaBool (*swipe)(int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t duration, void* trans_arg);

        MaaBool (*touch_down)(int32_t contact, int32_t x, int32_t y, int32_t pressure, void* trans_arg);

        MaaBool (*touch_move)(int32_t contact, int32_t x, int32_t y, int32_t pressure, void* trans_arg);

        MaaBool (*touch_up)(int32_t contact, void* trans_arg);

        MaaBool (*click_key)(int32_t keycode, void* trans_arg);

        MaaBool (*input_text)(const char* text, void* trans_arg);

        MaaBool (*key_down)(int32_t keycode, void* trans_arg);

        MaaBool (*key_up)(int32_t keycode, void* trans_arg);

        MaaBool (*scroll)(int32_t dx, int32_t dy, void* trans_arg);

        MaaBool (*relative_move)(int32_t dx, int32_t dy, void* trans_arg);

        /// Write result to buffer.
        MaaBool (*shell)(const char* cmd, int64_t timeout, void* trans_arg, /* out */ MaaStringBuffer* buffer);

        MaaBool (*inactive)(void* trans_arg);

        /// Write result (JSON string) to buffer. Optional, can be NULL.
        MaaBool (*get_info)(void* trans_arg, /* out */ MaaStringBuffer* buffer);
    };

#ifdef __cplusplus
}
#endif
