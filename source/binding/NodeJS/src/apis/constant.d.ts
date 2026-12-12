declare global {
    namespace maa {
        const Status: Record<'Invalid' | 'Pending' | 'Running' | 'Succeeded' | 'Failed' | 'Cancelled', Status>

        /**
         * Adb screencap method flags.
         *
         * Use bitwise OR to set the methods you need.
         * MaaFramework will test all provided methods and use the fastest available one.
         *
         * Default: All methods except RawByNetcat, MinicapDirect, MinicapStream
         *
         * Note: MinicapDirect and MinicapStream use lossy JPEG encoding, which may
         * significantly reduce template matching accuracy. Not recommended.
         *
         * | Method                | Speed      | Compatibility | Encoding | Notes                             |
         * |-----------------------|------------|---------------|----------|-----------------------------------|
         * | EncodeToFileAndPull   | Slow       | High          | Lossless |                                   |
         * | Encode                | Slow       | High          | Lossless |                                   |
         * | RawWithGzip           | Medium     | High          | Lossless |                                   |
         * | RawByNetcat           | Fast       | Low           | Lossless |                                   |
         * | MinicapDirect         | Fast       | Low           | Lossy    |                                   |
         * | MinicapStream         | Very Fast  | Low           | Lossy    |                                   |
         * | EmulatorExtras        | Very Fast  | Low           | Lossless | Emulators only: MuMu 12, LDPlayer 9, AVD, Androws, ModAVD |
         */
        const AdbScreencapMethod: Record<
            | 'EncodeToFileAndPull'
            | 'Encode'
            | 'RawWithGzip'
            | 'RawByNetcat'
            | 'MinicapDirect'
            | 'MinicapStream'
            | 'EmulatorExtras'
            | 'All'
            | 'Default',
            ScreencapOrInputMethods
        >

        /**
         * Adb input method flags.
         *
         * Use bitwise OR to set the methods you need.
         * MaaFramework will select the first available method according to priority.
         *
         * Priority (high to low): EmulatorExtras > Maatouch > MinitouchAndAdbKey > AdbShell
         *
         * Default: All methods except EmulatorExtras
         *
         * | Method               | Speed | Compatibility | Notes                                 |
         * |----------------------|-------|---------------|---------------------------------------|
         * | AdbShell             | Slow  | High          |                                       |
         * | MinitouchAndAdbKey   | Fast  | Medium        | Key press still uses AdbShell         |
         * | Maatouch             | Fast  | Medium        |                                       |
         * | EmulatorExtras       | Fast  | Low           | Emulators only: MuMu 12, Androws, ModAVD       |
         */
        const AdbInputMethod: Record<
            'AdbShell' | 'MinitouchAndAdbKey' | 'Maatouch' | 'EmulatorExtras' | 'All' | 'Default',
            ScreencapOrInputMethods
        >

        /** HarmonyOS HDC capture flags. SnapshotDisplayAndRecv is preferred before ScreenCap. */
        const HarmonyOSScreencapMethod: Record<
            'SnapshotDisplayAndRecv' | 'ScreenCap' | 'All' | 'Default',
            ScreencapOrInputMethods
        >

        /** HarmonyOS HDC Shell input flags. Independent down/up primitives are unsupported. */
        const HarmonyOSInputMethod: Record<'HdcShell' | 'All' | 'Default', ScreencapOrInputMethods>

        /** Only Attach is implemented. */
        const BrowserConnectionMode: Record<'Attach' | 'Launch' | 'Endpoint', number>
        const BrowserInputMethod: Record<'Mouse' | 'Touch', number>

        const IOSConnectionMethod: Record<'Auto' | 'USB' | 'WiFi', number>

        /**
         * iOS screencap method flags.
         *
         * Use bitwise OR to select the permitted backends. Video frames are preferred
         * when Stream is enabled; ScreenshotService provides a lossless RPC fallback.
         * Stream alone has no screenshot fallback. ScreenshotService alone starts no
         * video session or background video decoder. Stream carries lossy HEVC video.
         *
         * Default: All methods. Reported availability describes supported backends,
         * not a guarantee that every connected device/DDI exposes both services.
         */
        const IOSScreencapMethod: Record<
            | 'Stream'
            | 'ScreenshotService'
            | 'All'
            | 'Default',
            ScreencapOrInputMethods
        >

        /**
         * Win32 screencap method flags.
         *
         * Use bitwise OR to set the methods you need.
         * MaaFramework will test all provided methods and use the fastest available one.
         *
         * No default value. Client should choose one as default.
         *
         * Predefined combinations:
         * - Foreground: DXGI_DesktopDup_Window | ScreenDC
         * - Background: FramePool | PrintWindow
         *
         * Different applications use different rendering methods, there is no universal solution.
         *
         * | Method                  | Speed     | Compatibility | Require Admin | Background Support | Notes                            |
         * |-------------------------|-----------|---------------|---------------|--------------------|----------------------------------|
         * | GDI                     | Fast      | Medium        | No            | No                 |                                  |
         * | FramePool               | Very Fast | Medium        | No            | Yes                | Requires Windows 10 1903+        |
         * | DXGI_DesktopDup         | Very Fast | Low           | No            | No                 | Desktop duplication (full screen)|
         * | DXGI_DesktopDup_Window  | Very Fast | Low           | No            | No                 | Desktop duplication then crop    |
         * | PrintWindow             | Medium    | Medium        | No            | Yes                |                                  |
         * | ScreenDC                | Fast      | High          | No            | No                 |                                  |
         *
         * Note: FramePool and PrintWindow have built-in pseudo-minimize support —
         * when the target window is minimized, they make it transparent and click-through,
         * then restore it without activation, allowing screencap to continue.
         * Other screencap methods will fail when the target window is minimized.
         */
        const Win32ScreencapMethod: Record<
            | 'GDI'
            | 'FramePool'
            | 'DXGI_DesktopDup'
            | 'DXGI_DesktopDup_Window'
            | 'PrintWindow'
            | 'ScreenDC'
            | 'All'
            | 'Foreground'
            | 'Background',
            ScreencapOrInputMethods
        >

        /**
         * Win32 input method.
         *
         * No bitwise OR, select ONE method only.
         *
         * No default value. Client should choose one as default.
         *
         * Different applications process input differently, there is no universal solution.
         *
         * | Method                       | Compatibility | Require Admin | Seize Mouse | Background Support | Notes                                                       |
         * |------------------------------|---------------|---------------|--------------|--------------------|-------------------------------------------------------------|
         * | Seize                        | High          | No            | Yes          | No                 |                                                             |
         * | SendMessage                  | Medium        | Maybe         | No           | Yes                |                                                             |
         * | PostMessage                  | Medium        | Maybe         | No           | Yes                |                                                             |
         * | LegacyEvent                  | Low           | No            | Yes          | No                 |                                                             |
         * | PostThreadMessage            | Low           | Maybe         | No           | Yes                |                                                             |
         * | SendMessageWithCursorPos     | Medium        | Maybe         | Briefly      | Yes                | Designed for apps that check real cursor position           |
         * | PostMessageWithCursorPos     | Medium        | Maybe         | Briefly      | Yes                | Designed for apps that check real cursor position           |
         * | SendMessageWithWindowPos     | Medium        | Maybe         | No           | Yes                | Moves window to align target with cursor, then restores     |
         * | PostMessageWithWindowPos     | Medium        | Maybe         | No           | Yes                | Moves window to align target with cursor, then restores     |
         * | Interception                 | Medium        | Yes           | No           | No                 | Driver-level input injection via the Interception driver    |
         * | AnchoredTouch                | Medium        | Maybe         | No           | Yes                | Injects synthetic touch points, never moves the cursor       |
         *
         * Note:
         * - Admin rights mainly depend on the target application's privilege level.
         *   If the target runs as admin, MaaFramework should also run as admin for compatibility.
         * - "WithCursorPos" methods briefly move the cursor to target position, send message,
         *   then restore cursor position. This "briefly" seizes the mouse but won't block user operations.
         * - "AnchoredTouch" injects synthetic touch points, the target window receives WM_POINTER messages.
         *   The target window is briefly raised to topmost while the target point is occluded.
         *   Mouse only, select another method for keyboard input.
         */
        const Win32InputMethod: Record<
            | 'Seize'
            | 'SendMessage'
            | 'PostMessage'
            | 'LegacyEvent'
            | 'PostThreadMessage'
            | 'SendMessageWithCursorPos'
            | 'PostMessageWithCursorPos'
            | 'SendMessageWithWindowPos'
            | 'PostMessageWithWindowPos'
            | 'Interception'
            | 'AnchoredTouch',
            ScreencapOrInputMethods
        >

        /**
         * MacOS screencap method.
         *
         * No bitwise OR, select ONE method only.
         *
         * Default: ScreenCaptureKit
         *
         * | Method          | Speed     | Compatibility | Require Permission | Background Support | Notes                            |
         * |-----------------|-----------|---------------|--------------------|--------------------|----------------------------------|
         * | ScreenCaptureKit| Very Fast | High          | Screen Recording   | Yes                | Requires macOS 14.0+             |
         */
        const MacOSScreencapMethod: Record<'ScreenCaptureKit', ScreencapOrInputMethods>

        /**
         * MacOS input method.
         *
         * No bitwise OR, select ONE method only.
         *
         * Default: GlobalEvent
         *
         * | Method      | Compatibility | Require Permission | Background Support | Notes                            |
         * |-------------|---------------|--------------------|--------------------|----------------------------------|
         * | GlobalEvent | High          | Accessibility      | No                 |                                  |
         * | PostToPid   | Medium        | Accessibility      | Yes                |                                  |
         * | Gesture     | Experimental  | Accessibility      | Yes                | Native iOS apps; contact 0 only  |
         */
        const MacOSInputMethod: Record<
            | 'GlobalEvent'
            | 'PostToPid'
            | 'Gesture',
            ScreencapOrInputMethods
        >

        /**
         * Linux screencap method.
         *
         * No bitwise OR, select ONE method only.
         *
         * No default value. Client should choose one as default.
         *
         * | Method    | Description                                                       |
         * |-----------|-------------------------------------------------------------------|
         * | Wlr       | Screencap using `wlr-screencopy-unstable-v1` protocol (deprecated upstream, prefer ExtImage) |
         * | ExtImage  | Screencap using `ext-image-copy-capture-v1` protocol              |
         * | PipeWire  | Screencap using PipeWire (portal fd or session-daemon node)      |
         * | Weston    | Output capture using the privileged `weston_capture_v1` protocol |
         */
        const LinuxScreencapMethod: Record<
            | 'Wlr'
            | 'ExtImage'
            | 'PipeWire'
            | 'Weston',
            ScreencapOrInputMethods
        >

        /**
         * Linux input method.
         *
         * No bitwise OR, select ONE method only.
         *
         * No default value. Client should choose one as default.
         *
         * | Method  | Description                                                                              |
         * |---------|------------------------------------------------------------------------------------------|
         * | Wlr     | Input using `virtual-keyboard-unstable-v1` and `wlr-virtual-pointer-unstable-v1` protocol |
         * | UInput  | Input using `/dev/uinput`                                                                |
         * | Libei   | Input using libei (EIS socket, e.g. the one provided by gamescope)                        |
         */
        const LinuxInputMethod: Record<
            | 'Wlr'
            | 'UInput'
            | 'Libei',
            ScreencapOrInputMethods
        >
        const GamepadType: Record<'Xbox360' | 'DualShock4', Uint64>
    }
}
export {}
