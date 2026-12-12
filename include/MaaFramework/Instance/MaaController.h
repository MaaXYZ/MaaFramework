/**
 * @file MaaController.h
 * @author
 * @brief The controller interface. See \ref MaaControllerPostRequest for details on how to post requests to the controller.
 *
 * @copyright Copyright (c) 2024
 *
 */

// IWYU pragma: private, include <MaaFramework/MaaAPI.h>

#pragma once

#include "../MaaDef.h"
#include "../MaaPort.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct MaaCustomControllerCallbacks MaaCustomControllerCallbacks;

    MAA_FRAMEWORK_API MaaController* MaaAdbControllerCreate(
        const char* adb_path,
        const char* address,
        MaaAdbScreencapMethod screencap_methods,
        MaaAdbInputMethod input_methods,
        const char* config,
        const char* agent_path);

    /**
     * Create a HarmonyOS controller using an HDC executable supplied by the integrator.
     * An empty hdc_serial requires exactly one device in `hdc list targets`.
     * config must be a JSON object and is currently reserved rather than consumed.
     * agent_path is reserved for a future device-side agent and may be empty.
     * Independent touch down/move/up and key down/up fail explicitly.
     */
    MAA_FRAMEWORK_API MaaController* MaaHarmonyOSControllerCreate(
        const char* hdc_path,
        const char* hdc_serial,
        MaaHarmonyOSScreencapMethod screencap_methods,
        MaaHarmonyOSInputMethod input_methods,
        const char* config,
        const char* agent_path);

    /**
     * Create a browser controller. config is a JSON object.
     * Attach reads DevToolsActivePort in the default or supplied user_data_dir.
     * Endpoint requires an HTTP or browser WebSocket endpoint. Both modes require explicit page selection.
     * Launch requires url and an empty target_id. Optional fields are executable, user_data_dir, headless,
     * width and height. The first page query or connection starts the browser. Destroying the controller closes it.
     */
    MAA_FRAMEWORK_API MaaController* MaaBrowserControllerCreate(
        MaaBrowserConnectionMode mode, const char* target_id, MaaBrowserInputMethod input_method, const char* config);

    /** Local setup only. May start Chrome or prompt for approval. Returns a JSON array of {target_id, title, url}. */
    MAA_FRAMEWORK_API MaaBool MaaBrowserControllerFindPages(MaaController* controller, MaaStringBuffer* buffer);

    /** Local setup only. Select a page by ID before posting the connection. */
    MAA_FRAMEWORK_API MaaBool MaaBrowserControllerSetTarget(MaaController* controller, const char* target_id);

    /**
     * Create an iOS controller using a running XDeviceBridge server.
     * udid is required; transport and capture selections use their iOS enums.
     * config_json: optional server_port (XDB_PORT or 17423), wifi_address, wifi_port (49152),
     * shared_control (false), max_bitrate (omitted, bit/s), max_fps (0/unlimited), hardware_decode (false).
     * Video options apply to Stream; max_fps limits receiver output, not device encoding.
     * max_bitrate and max_fps require xdb Server 1.6.0 or later.
     * xdb owns phone credentials and DDI setup.
     * Stream obtains decoded BGRA; ScreenshotService obtains lossless PNG.
     * Touch coordinates use the last delivered image geometry; contacts 0..4 are supported.
     * Text accepts US-layout ASCII, tab and newline; unsupported text is rejected.
     */
    MAA_FRAMEWORK_API MaaController* MaaIOSControllerCreate(
        const char* udid,
        MaaIOSScreencapMethod screencap_methods,
        MaaIOSConnectionMethod connection_method,
        const char* config_json);

    /** Pass a null hWnd to connect to the host and use the desktop or select a window later with BindTarget. */
    MAA_FRAMEWORK_API MaaController* MaaWin32ControllerCreate(
        void* hWnd,
        MaaWin32ScreencapMethod screencap_method,
        MaaWin32InputMethod mouse_method,
        MaaWin32InputMethod keyboard_method);

    /**
     * @brief Create a macOS controller for native macOS applications.
     *
     * @param window_id The CGWindowID of the target window (0 for desktop).
     * @param screencap_method macOS screencap method to use.
     * @param input_method macOS input method to use.
     * @return The controller handle, or nullptr on failure.
     *
     * @note This controller is designed for native macOS applications.
     * @note Requires Screen Recording permission for screencap.
     * @note Input simulation requires Accessibility permission.
     * @note Some features are not supported: start_app, stop_app, scroll.
     * @note Only single touch is supported (contact must be 0).
     */
    MAA_FRAMEWORK_API MaaController*
        MaaMacOSControllerCreate(uint32_t window_id, MaaMacOSScreencapMethod screencap_method, MaaMacOSInputMethod input_method);

    /**
     * @brief Create an Android native controller backed by MaaAndroidNativeControlUnit.
     *
     * @param config_json JSON config for the control unit. Required fields:
     *                    - library_path: path to the Android native control unit library
     *                    - screen_resolution.width / screen_resolution.height: raw screenshot and touch resolution
     *                    Optional fields:
     *                    - display_id: target display id, defaults to 0
     *                    - force_stop: whether to force stop before start_app, defaults to false
     * @return The controller handle, or nullptr on failure.
     *
     * @note This controller is only available on Android.
     * @note The configured screen_resolution must match the control unit's raw screenshot/touch coordinate space.
     * @note Multi-touch is supported: contact is the finger id (0 for the first finger). The external
     *       library's TouchArgs must carry contact.
     */
    MAA_FRAMEWORK_API MaaController* MaaAndroidNativeControllerCreate(const char* config_json);

    /**
     * @brief Create a controller for a listening IPC Controller Provider.
     * @param connection UTF-8 JSON containing a loopback TCP endpoint and a nonempty token.
     * @return A controller that owns a copy of the connection details, or NULL for an invalid connection string.
     * @note MaaControllerPostConnection performs the handshake. Treat the connection string as a credential.
     */
    MAA_FRAMEWORK_API MaaController* MaaIpcControllerCreate(const char* connection);

    /// Borrows the frozen callback table, its functions and controller_arg until the last control unit reference is released.
    MAA_FRAMEWORK_API MaaController* MaaCustomControllerCreate(MaaCustomControllerCallbacks* controller, void* controller_arg);

    /**
     * Pass MAA_CUSTOM_CONTROLLER_ABI_VERSION and the byte size of the caller's table.
     * Copies complete known slots during creation. Omitted trailing slots are NULL and unknown trailing slots are ignored.
     * Keep the callback functions and controller_arg (passed as trans_arg) valid until the last control unit reference is released.
     * Returns NULL for an unsupported ABI version, a NULL table, or a known prefix that is empty or ends within a slot.
     */
    MAA_FRAMEWORK_API MaaController* MaaCustomControllerCreateV2(
        const MaaCustomControllerCallbacks* controller,
        void* controller_arg,
        uint32_t abi_version,
        MaaSize struct_size);

    /**
     * Load an exact UTF-8 library path and call its native controller factory.
     * config_json is a UTF-8 JSON object string. Pass NULL to use "{}".
     * Returns a new controller to connect and destroy, or NULL on failure (see the log).
     */
    MAA_FRAMEWORK_API MaaController* MaaCustomControllerCreateFromLibrary(const char* library_path, const char* config_json);

    /**
     * @brief Create a debug controller that serves images from a directory.
     *
     * @param read_path Path to a directory of images (or a single image file).
     *                  Images are loaded on connect and cycled through on each screencap request.
     *                  All input operations (click, swipe, etc.) are no-ops that return success.
     * @return The controller handle, or nullptr on failure.
     */
    MAA_FRAMEWORK_API MaaController* MaaDbgControllerCreate(const char* read_path);

    /**
     * @brief Create a replay controller that replays recorded operations.
     *
     * @param recording_path Path to the recording JSONL file written by MaaRecordControllerCreate.
     *                       Screenshot image paths in the file are resolved relative to this file's parent directory.
     * @return The controller handle, or nullptr on failure.
     */
    MAA_FRAMEWORK_API MaaController* MaaReplayControllerCreate(const char* recording_path);

    /**
     * @brief Create a record controller that wraps an existing controller and records all operations.
     *
     * @param inner The inner controller to forward all operations to. Must not be null.
     *              The record controller does NOT take ownership of the inner controller.
     * @param recording_path Path to the recording JSONL file to write.
     *                       Screenshot images will be saved to a "{stem}-Screenshot" folder
     *                       in the same directory as this file.
     *                       The recorded file can be replayed using MaaReplayControllerCreate.
     * @return The record controller handle, or nullptr on failure.
     */
    MAA_FRAMEWORK_API MaaController* MaaRecordControllerCreate(MaaController* inner, const char* recording_path);

    /**
     * @brief Create a PlayCover controller for macOS.
     *
     * @param address The PlayTools service address in "host:port" format.
     * @param uuid The application bundle identifier (e.g., "com.hypergryph.arknights").
     * @return The controller handle, or nullptr on failure.
     *
     * @note This controller is designed for PlayCover on macOS.
     * @note Some features are not supported: start_app, input_text, click_key, key_down, key_up, scroll.
     */
    MAA_FRAMEWORK_API MaaController* MaaPlayCoverControllerCreate(const char* address, const char* uuid);

    /**
     * @brief Create a wlroots controller for Linux.
     *
     * @deprecated Use MaaLinuxControllerCreate instead.
     */
    MAA_FRAMEWORK_API MaaController* MaaWlRootsControllerCreate(const char* wlr_socket_path, MaaBool use_win32_vk_code);

    /**
     * @brief Create a KWin / Linux Wayland controller via PipeWire and /dev/uinput.
     *
     * @deprecated Use MaaLinuxControllerCreate instead.
     */
    MAA_FRAMEWORK_API MaaController*
        MaaKWinControllerCreate(const char* device_node, int screen_width, int screen_height, MaaBool use_win32_vk_code);

    /**
     * @brief Create a Linux controller for native Linux applications.
     * @param config_json JSON config for the control unit. Required fields:
     *                    - screencap_method: screencap method to use, see MaaLinuxScreencapMethod.
     *                    - input_method: input method to use, see MaaLinuxInputMethod.
     *                    Wlroots / ExtImage Required fields:
     *                    - wlr_socket_path: wayland socket path (e.g., "/run/user/1000/wayland-0").
     *                    Weston Required fields:
     *                    - weston_socket_path: Wayland socket path. Discover online compositors
     *                      with MaaToolkitDesktopWindowFindAll (on Linux the class_name is the
     *                      full socket path). A relative name is resolved under XDG_RUNTIME_DIR.
     *                    PipeWire monitor capture (via xdg-desktop-portal):
     *                    - pw_socket_fd: The PipeWire socket FD (from the ScreenCast portal).
     *                    - pw_node_id: The PipeWire Node ID.
     *                    PipeWire session-daemon node capture (gamescope etc.):
     *                    - pw_node_id: attach to a session-daemon node directly; discover the
     *                      node with MaaToolkitGamescopeInstanceFindAll.
     *                    UInput Optional fields:
     *                    - uinput_path: The uinput device node path, default is "/dev/uinput".
     *                    - uinput_screen_width / uinput_screen_height: screen size for the uinput
     *                      absolute axis range. Optional.
     *                    Libei (EIS) Required fields:
     *                    - eis_socket_path: the EIS socket path, e.g. "/run/user/1000/gamescope-0-ei".
     *                    Optional fields:
     *                    - use_win32_vk_code: If true, key codes passed to click_key / key_down / key_up are
     *                      interpreted as Win32 Virtual-Key codes (VK_*) and translated to Linux evdev codes
     *                      internally. If false, key codes are passed through as raw evdev codes.
     * @return The controller handle, or nullptr on failure.
     *
     * @note This controller is only available on Linux.
     * @note UInput Requires write permission to /dev/uinput (typically via the "input" group).
     *       It is recommended to configure a udev rule:
     *       KERNEL=="uinput", MODE="0660", GROUP="input".
     */
    MAA_FRAMEWORK_API MaaController* MaaLinuxControllerCreate(const char* config_json);

    /**
     * @brief Create a virtual gamepad controller for Windows.
     *
     * @param hWnd Window handle for screencap (optional, can be nullptr if screencap not needed).
     * @param gamepad_type Type of virtual gamepad (MaaGamepadType_Xbox360 or MaaGamepadType_DualShock4).
     * @param screencap_method Win32 screencap method to use. Ignored if hWnd is nullptr.
     * @return The controller handle, or nullptr on failure.
     *
     * @note Requires ViGEm Bus Driver to be installed on the system.
     * @note For gamepad control, use:
     *       - click_key/key_down/key_up: For digital buttons (A, B, X, Y, LB, RB, etc.)
     *         See MaaGamepadButton_* constants for available buttons.
     *       - touch_down/touch_move/touch_up: For analog inputs (sticks and triggers)
     *         - contact 0 (MaaGamepadTouch_LeftStick): Left stick (x: -32768~32767, y: -32768~32767)
     *         - contact 1 (MaaGamepadTouch_RightStick): Right stick (x: -32768~32767, y: -32768~32767)
     *         - contact 2 (MaaGamepadTouch_LeftTrigger): Left trigger (pressure: 0~255, x/y ignored)
     *         - contact 3 (MaaGamepadTouch_RightTrigger): Right trigger (pressure: 0~255, x/y ignored)
     * @note click and swipe are not directly supported for gamepad.
     * @note input_text, start_app, stop_app, scroll are not supported.
     * @see MaaGamepadButton, MaaGamepadTouch, MaaGamepadType
     */
    MAA_FRAMEWORK_API MaaController*
        MaaGamepadControllerCreate(void* hWnd, MaaGamepadType gamepad_type, MaaWin32ScreencapMethod screencap_method);

    MAA_FRAMEWORK_API void MaaControllerDestroy(MaaController* ctrl);

    MAA_FRAMEWORK_API MaaSinkId MaaControllerAddSink(MaaController* ctrl, MaaEventCallback sink, void* trans_arg);

    MAA_FRAMEWORK_API void MaaControllerRemoveSink(MaaController* ctrl, MaaSinkId sink_id);

    MAA_FRAMEWORK_API void MaaControllerClearSinks(MaaController* ctrl);

    /**
     * @param[in] value
     */
    MAA_FRAMEWORK_API MaaBool MaaControllerSetOption(
        MaaController* ctrl,
        MaaCtrlOption key,
        MaaOptionValue value /**< byte array, int*, char*, bool* */,
        MaaOptionValueSize val_size);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostConnection(MaaController* ctrl);

    /**
     * @brief Post a tap at (x, y).
     *
     * @note x/y are in the coordinate space of the **scaled** screenshot returned by
     *       MaaControllerCachedImage, not raw device pixels. The framework rescales them
     *       back to the raw space before handing them to the control unit
     *       (MaaControllerGetResolution reports that raw size; setting
     *       MaaCtrlOption_ScreenshotUseRawSize makes the two spaces identical).
     * @see MaaControllerPostScreencap, MaaControllerGetResolution, MaaCtrlOption_ScreenshotUseRawSize
     */
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostClick(MaaController* ctrl, int32_t x, int32_t y);

    // for adb controller, contact means finger id (0 for first finger, 1 for second finger, etc)
    // for win32 controller, contact means mouse button id (0 for left, 1 for right, 2 for middle)
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostClickV2(MaaController* ctrl, int32_t x, int32_t y, int32_t contact, int32_t pressure);

    MAA_FRAMEWORK_API MaaCtrlId
        MaaControllerPostSwipe(MaaController* ctrl, int32_t x1, int32_t y1, int32_t x2, int32_t y2, int32_t duration);

    // for adb controller, contact means finger id (0 for first finger, 1 for second finger, etc)
    // for win32 controller, contact means mouse button id (0 for left, 1 for right, 2 for middle)
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostSwipeV2(
        MaaController* ctrl,
        int32_t x1,
        int32_t y1,
        int32_t x2,
        int32_t y2,
        int32_t duration,
        int32_t contact,
        int32_t pressure);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostClickKey(MaaController* ctrl, int32_t keycode);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostInputText(MaaController* ctrl, const char* text);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostStartApp(MaaController* ctrl, const char* intent);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostStopApp(MaaController* ctrl, const char* intent);

    // for adb controller, contact means finger id (0 for first finger, 1 for second finger, etc)
    // for win32 controller, contact means mouse button id (0 for left, 1 for right, 2 for middle)
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostTouchDown(MaaController* ctrl, int32_t contact, int32_t x, int32_t y, int32_t pressure);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostTouchMove(MaaController* ctrl, int32_t contact, int32_t x, int32_t y, int32_t pressure);

    // for adb controller, contact means finger id (0 for first finger, 1 for second finger, etc)
    // for win32 controller, contact means mouse button id (0 for left, 1 for right, 2 for middle)
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostTouchUp(MaaController* ctrl, int32_t contact);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostRelativeMove(MaaController* ctrl, int32_t dx, int32_t dy);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostKeyDown(MaaController* ctrl, int32_t keycode);

    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostKeyUp(MaaController* ctrl, int32_t keycode);

    /**
     * @brief Post a screenshot request to the controller.
     *
     * @param ctrl The controller handle.
     * @return The control id of the screenshot action.
     *
     * @note The screenshot image is scaled according to the screenshot target size settings (long side / short side).
     *       Use MaaControllerGetResolution to get the raw (unscaled) device resolution.
     * @see MaaControllerCachedImage, MaaControllerSetOption, MaaControllerGetResolution
     */
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostScreencap(MaaController* ctrl);

    /**
     * @brief Post a scroll action to the controller.
     *
     * @param ctrl The controller handle.
     * @param dx The horizontal scroll delta. Positive values scroll right, negative values scroll left.
     * @param dy The vertical scroll delta. Positive values scroll up, negative values scroll down.
     * @return The control id of the scroll action.
     *
     * @note Scroll is supported by Win32, macOS, Browser and custom controllers that implement scroll.
     * @note If the controller does not support scroll, the action will fail. Use MaaControllerStatus or
     * MaaControllerWait to check the result.
     * @note The dx/dy values are sent directly as scroll increments. Using multiples of 120 (WHEEL_DELTA) is
     * recommended for best compatibility.
     */
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostScroll(MaaController* ctrl, int32_t dx, int32_t dy);

    /**
     * @brief Post an inactive request to the controller.
     *
     * @param ctrl The controller handle.
     * @return The control id of the inactive action.
     *
     * @note For Win32 controllers, this restores window position (removes topmost) and unblocks user input.
     * @note For HarmonyOS controllers, this attempts temporary-file cleanup while keeping the device connection and monitor alive
     * (the monitor is stopped on destruction or explicit reconnect).
     * @note Browser controllers disconnect the debugger and leave the tab open. Reconnect before the next task batch.
     * @note For other controllers, this is a no-op that always succeeds.
     */
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostInactive(MaaController* ctrl);

    /**
     * @brief Post a shell command to the controller.
     *
     * @param ctrl The controller handle.
     * @param cmd The shell command to execute.
     * @param timeout Timeout in milliseconds. Default is 20000 (20 seconds).
     * @return The control id of the shell action.
     *
     * @note Supported by ADB, HarmonyOS and custom controllers that implement the shell callback.
     *       HarmonyOS success reports transport completion, not the device-side exit status.
     * @see MaaControllerGetShellOutput
     */
    MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostShell(MaaController* ctrl, const char* cmd, int64_t timeout);

    /**
     * @brief Get the cached shell command output.
     *
     * @param ctrl The controller handle.
     * @param buffer The output buffer to store the command result.
     * @return true if the output is available, false otherwise.
     *
     * @note This returns the output from the most recent shell command execution.
     */
    MAA_FRAMEWORK_API MaaBool MaaControllerGetShellOutput(const MaaController* ctrl, /* out */ MaaStringBuffer* buffer);

    MAA_FRAMEWORK_API MaaStatus MaaControllerStatus(const MaaController* ctrl, MaaCtrlId id);

    MAA_FRAMEWORK_API MaaStatus MaaControllerWait(const MaaController* ctrl, MaaCtrlId id);

    MAA_FRAMEWORK_API MaaBool MaaControllerConnected(const MaaController* ctrl);

    /**
     * @brief Get the cached screenshot image.
     *
     * @param ctrl The controller handle.
     * @param buffer The output buffer to store the screenshot image.
     * @return true if the screenshot is available, false otherwise.
     *
     * @note The returned image is scaled according to the screenshot target size settings (long side / short side).
     *       The image dimensions may differ from the raw device resolution.
     *       Use MaaControllerGetResolution to get the raw (unscaled) device resolution.
     * @see MaaControllerPostScreencap, MaaControllerSetOption, MaaControllerGetResolution
     */
    MAA_FRAMEWORK_API MaaBool MaaControllerCachedImage(const MaaController* ctrl, /* out */ MaaImageBuffer* buffer);

    MAA_FRAMEWORK_API MaaBool MaaControllerGetUuid(MaaController* ctrl, /* out */ MaaStringBuffer* buffer);

    /**
     * @brief Get the raw (unscaled) device resolution.
     *
     * @param ctrl The controller handle.
     * @param[out] width Output parameter for the raw width.
     * @param[out] height Output parameter for the raw height.
     * @return true if the resolution is available, false otherwise (e.g., not connected or no screenshot taken yet).
     *
     * @note This returns the actual device screen resolution before any scaling.
     *       The screenshot obtained via MaaControllerCachedImage is scaled according to the screenshot target size settings,
     *       so its dimensions may differ from this raw resolution.
     * @see MaaControllerCachedImage, MaaControllerPostScreencap
     */
    MAA_FRAMEWORK_API MaaBool MaaControllerGetResolution(const MaaController* ctrl, /* out */ int32_t* width, /* out */ int32_t* height);

    /**
     * @brief Get controller information as a JSON string.
     *
     * @param ctrl The controller handle.
     * @param buffer The output buffer to store the JSON string.
     * @return true if the info is available, false otherwise.
     *
     * @note Returns controller-specific information including type, constructor parameters and current state.
     *       The returned JSON always contains a "type" field indicating the controller type.
     */
    MAA_FRAMEWORK_API MaaBool MaaControllerGetInfo(const MaaController* ctrl, /* out */ MaaStringBuffer* buffer);

    MAA_DEPRECATED MAA_FRAMEWORK_API MaaCtrlId MaaControllerPostPressKey(MaaController* ctrl, int32_t keycode);

#ifdef __cplusplus
}
#endif
