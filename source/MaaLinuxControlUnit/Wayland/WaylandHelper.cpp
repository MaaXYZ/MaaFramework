#include "WaylandHelper.h"

#include "MaaUtils/Logger.h"

#include <linux/input-event-codes.h>

#define DEFAULT_DELETER(TypeName, DeleteFunction)                   \
    namespace std                                                   \
    {                                                               \
    void default_delete<TypeName>::operator()(TypeName* ptr)        \
    {                                                               \
        LogDebug << "Delete protocol " #TypeName << VAR_VOIDP(ptr); \
        DeleteFunction(ptr);                                        \
    }                                                               \
    }

DEFAULT_DELETER(wl_display, wl_display_disconnect)
DEFAULT_DELETER(wl_registry, wl_registry_destroy)
DEFAULT_DELETER(wl_output, wl_output_destroy)
DEFAULT_DELETER(wl_shm, wl_shm_destroy)
DEFAULT_DELETER(wl_seat, wl_seat_destroy)
DEFAULT_DELETER(wl_shm_pool, wl_shm_pool_destroy)
DEFAULT_DELETER(wl_buffer, wl_buffer_destroy)
DEFAULT_DELETER(wl_callback, wl_callback_destroy)
DEFAULT_DELETER(zwlr_screencopy_manager_v1, zwlr_screencopy_manager_v1_destroy)
DEFAULT_DELETER(zwlr_screencopy_frame_v1, zwlr_screencopy_frame_v1_destroy)
DEFAULT_DELETER(zwlr_virtual_pointer_manager_v1, zwlr_virtual_pointer_manager_v1_destroy)
DEFAULT_DELETER(zwlr_virtual_pointer_v1, zwlr_virtual_pointer_v1_destroy)
DEFAULT_DELETER(zwp_virtual_keyboard_manager_v1, zwp_virtual_keyboard_manager_v1_destroy)
DEFAULT_DELETER(zwp_virtual_keyboard_v1, zwp_virtual_keyboard_v1_destroy)
DEFAULT_DELETER(ext_image_copy_capture_manager_v1, ext_image_copy_capture_manager_v1_destroy)
DEFAULT_DELETER(ext_image_copy_capture_session_v1, ext_image_copy_capture_session_v1_destroy)
DEFAULT_DELETER(ext_image_copy_capture_frame_v1, ext_image_copy_capture_frame_v1_destroy)
DEFAULT_DELETER(ext_output_image_capture_source_manager_v1, ext_output_image_capture_source_manager_v1_destroy)
DEFAULT_DELETER(ext_image_capture_source_v1, ext_image_capture_source_v1_destroy)
DEFAULT_DELETER(weston_capture_v1, weston_capture_v1_destroy)
DEFAULT_DELETER(weston_capture_source_v1, weston_capture_source_v1_destroy)

#undef DEFAULT_DELETER

MAA_CTRL_UNIT_NS_BEGIN

int WaylandHelper::depressed_key_modifiers(int key)
{
    switch (key) {
    case KEY_LEFTSHIFT:
    case KEY_RIGHTSHIFT:
        return 1;
    case KEY_CAPSLOCK:
        return 2;
    case KEY_LEFTCTRL:
    case KEY_RIGHTCTRL:
        return 4;
    case KEY_LEFTALT:
    case KEY_RIGHTALT:
        return 8;  // Mod1
    case KEY_NUMLOCK:
        return 16; // Mod2
    case KEY_LEFTMETA:
    case KEY_RIGHTMETA:
        return 64; // Mod4
    default:
        return 0;
    }
}

int WaylandHelper::locked_key_modifiers(int key)
{
    switch (key) {
    case KEY_CAPSLOCK:
        return 2;
    case KEY_NUMLOCK:
        return 16; // Mod2
    default:
        return 0;
    }
}

MAA_CTRL_UNIT_NS_END
