import ctypes
import platform
from collections.abc import Iterator
from dataclasses import dataclass
from enum import IntEnum
from typing import Any, Callable, Optional, Union

import numpy
from strenum import StrEnum  # For Python 3.9/3.10

__all__ = [
    # Primitive ctypes aliases
    "MaaBool",
    "MaaSize",
    "MaaNullSize",
    "MaaId",
    "MaaCtrlId",
    "MaaResId",
    "MaaTaskId",
    "MaaRecoId",
    "MaaActId",
    "MaaNodeId",
    "MaaWfId",
    "MaaSinkId",
    "MaaInvalidId",
    "MaaStatus",
    "MaaLoggingLevel",
    "MaaOptionValueSize",
    "MaaOptionValue",
    "MaaOption",
    "MaaGlobalOption",
    "MaaCtrlOption",
    "MaaResOption",
    # Handle aliases
    "MaaStringBufferHandle",
    "MaaImageBufferHandle",
    "MaaRectHandle",
    "MaaStringListBufferHandle",
    "MaaImageListBufferHandle",
    "MaaResourceHandle",
    "MaaControllerHandle",
    "MaaTaskerHandle",
    "MaaContextHandle",
    "MaaAgentClientHandle",
    "MaaToolkitAdbDeviceListHandle",
    "MaaToolkitAdbDeviceHandle",
    "MaaToolkitBrowserPageListHandle",
    "MaaToolkitBrowserPageHandle",
    "MaaToolkitHarmonyOSDeviceListHandle",
    "MaaToolkitHarmonyOSDeviceHandle",
    "MaaToolkitDesktopWindowListHandle",
    "MaaToolkitDesktopWindowHandle",
    "MaaToolkitWin32ChildSessionHandle",
    "MaaToolkitGamescopeInstanceListHandle",
    "MaaToolkitGamescopeInstanceHandle",
    "MaaToolkitPortalHelperHandle",
    "MaaMacOSPermission",
    # Bitmask / method aliases
    "MaaAdbScreencapMethod",
    "MaaAdbInputMethod",
    "MaaWin32ScreencapMethod",
    "MaaWin32InputMethod",
    "MaaMacOSScreencapMethod",
    "MaaMacOSInputMethod",
    "MaaLinuxScreencapMethod",
    "MaaLinuxInputMethod",
    "MaaIOSScreencapMethod",
    "MaaHarmonyOSScreencapMethod",
    "MaaHarmonyOSInputMethod",
    "MaaGamepadType",
    "MaaControllerFeature",
    # FFI callback factories
    "FUNCTYPE",
    "MaaEventCallback",
    "MaaCustomRecognitionCallback",
    "MaaCustomActionCallback",
    "MaaCustomControllerCallbacks",
    # Enums
    "MaaStatusEnum",
    "MaaGlobalOptionEnum",
    "MaaCtrlOptionEnum",
    "MaaInferenceDeviceEnum",
    "MaaInferenceExecutionProviderEnum",
    "MaaResOptionEnum",
    "MaaAdbScreencapMethodEnum",
    "MaaAdbInputMethodEnum",
    "MaaWin32ScreencapMethodEnum",
    "MaaWin32InputMethodEnum",
    "MaaMacOSScreencapMethodEnum",
    "MaaMacOSInputMethodEnum",
    "MaaLinuxScreencapMethodEnum",
    "MaaLinuxInputMethodEnum",
    "BrowserConnection",
    "MaaBrowserConnection",
    "MaaBrowserConnectionMode",
    "MaaBrowserConnectionModeEnum",
    "MaaBrowserInputMethod",
    "MaaBrowserInputMethodEnum",
    "MaaIOSScreencapMethodEnum",
    "MaaIOSConnectionMethod",
    "MaaIOSConnectionMethodEnum",
    "MaaHarmonyOSScreencapMethodEnum",
    "MaaHarmonyOSInputMethodEnum",
    "MaaGamepadTypeEnum",
    "MaaGamepadButtonEnum",
    "MaaGamepadContactEnum",
    "MaaControllerFeatureEnum",
    "MaaMacOSPermissionEnum",
    "AlgorithmEnum",
    "ActionEnum",
    "LoggingLevelEnum",
    # Core types
    "Status",
    "Point",
    "Rect",
    "PointType",
    "RectType",
    # Recognition / action results
    "BoxAndScoreResult",
    "TemplateMatchResult",
    "BoxAndCountResult",
    "FeatureMatchResult",
    "ColorMatchResult",
    "OCRResult",
    "NeuralNetworkResult",
    "NeuralNetworkClassifyResult",
    "NeuralNetworkDetectResult",
    "CustomRecognitionResult",
    "AndRecognitionResult",
    "OrRecognitionResult",
    "RecognitionResult",
    "RecognitionDetail",
    "ClickActionResult",
    "LongPressActionResult",
    "SwipeActionResult",
    "MultiSwipeActionResult",
    "ClickKeyActionResult",
    "LongPressKeyActionResult",
    "InputTextActionResult",
    "BindTargetActionResult",
    "AppActionResult",
    "ScrollActionResult",
    "TouchActionResult",
    "ShellActionResult",
    "ActionResult",
    "ActionDetail",
    "WaitFreezesDetail",
    "NodeDetail",
    "TaskDetail",
    # Result lookup maps
    "AlgorithmResultDict",
    "ActionResultDict",
]

MaaBool = ctypes.c_uint8
MaaSize = ctypes.c_size_t
MaaNullSize = MaaSize(-1)

MaaId = ctypes.c_int64
MaaCtrlId = MaaId
MaaResId = MaaId
MaaTaskId = MaaId
MaaRecoId = MaaId
MaaActId = MaaId
MaaNodeId = MaaId
MaaWfId = MaaId
MaaSinkId = MaaId
MaaInvalidId = MaaId(0)

MaaStringBufferHandle = ctypes.c_void_p
MaaImageBufferHandle = ctypes.c_void_p
MaaRectHandle = ctypes.c_void_p
MaaStringListBufferHandle = ctypes.c_void_p
MaaImageListBufferHandle = ctypes.c_void_p

MaaResourceHandle = ctypes.c_void_p
MaaControllerHandle = ctypes.c_void_p
MaaTaskerHandle = ctypes.c_void_p
MaaContextHandle = ctypes.c_void_p

MaaStatus = ctypes.c_int32


class MaaStatusEnum(IntEnum):
    invalid = 0
    pending = 1000
    running = 2000
    succeeded = 3000
    failed = 4000
    cancelled = 6000


MaaLoggingLevel = ctypes.c_int32


MaaOptionValueSize = ctypes.c_uint64
MaaOptionValue = ctypes.c_void_p

MaaOption = ctypes.c_int32
MaaGlobalOption = MaaOption
MaaCtrlOption = MaaOption
MaaResOption = MaaOption


class MaaGlobalOptionEnum(IntEnum):
    Invalid = 0

    # Log dir
    #
    # value: string, eg: "C:\\Users\\Administrator\\Desktop\\log"; val_size: string length
    LogDir = 1

    # Whether to save draw
    #
    # value: bool, eg: true; val_size: sizeof(bool)
    SaveDraw = 2

    # Deprecated
    # Dump all screenshots and actions
    #
    # Recording will evaluate to true if any of this or MaaCtrlOptionEnum::MaaCtrlOption_Recording
    # is true. value: bool, eg: true; val_size: sizeof(bool)
    # Recording = 3

    # The level of log output to stdout
    #
    # value, val_size: sizeof(MaaLoggingLevel)
    # default value is MaaLoggingLevel_Error
    StdoutLevel = 4

    # Whether to show hit draw
    #
    # value: bool, eg: true; val_size: sizeof(bool)
    ShowHitDraw = 5

    # Whether to debug
    #
    # value: bool, eg: true; val_size: sizeof(bool)
    DebugMode = 6

    # Whether to save screenshot on error
    #
    # value: bool, eg: true; val_size: sizeof(bool)
    SaveOnError = 7

    # Image quality for draw images
    #
    # value: int, eg: 85; val_size: sizeof(int)
    # default value is 85, range: [0, 100]
    DrawQuality = 8

    # Recognition image cache limit
    #
    # value: size_t, eg: 4096; val_size: sizeof(size_t)
    # default value is 4096
    RecoImageCacheLimit = 9
    RecoImageRaw = 10
    RecoImageDraws = 11
    RecoImageCacheBytes = 12
    CaptureConfig = 13


class MaaCtrlOptionEnum(IntEnum):
    Invalid = 0

    # Only one of long and short side can be set, and the other is automatically scaled according to
    # the aspect ratio.
    # value: int, eg: 1920; val_size: sizeof(int)
    ScreenshotTargetLongSide = 1

    # Only one of long and short side can be set, and the other is automatically scaled according to
    # the aspect ratio.
    # value: int, eg: 1080; val_size: sizeof(int)
    ScreenshotTargetShortSide = 2

    # Screenshot use raw size without scaling.
    # Please note that this option may cause incorrect coordinates on user devices with different
    # resolutions if scaling is not performed.
    # value: bool, eg: true; val_size: sizeof(bool)
    ScreenshotUseRawSize = 3

    # Enable or disable mouse-lock-follow mode for Win32 controllers.
    # This is designed for TPS/FPS games that lock the mouse to their window in the background.
    # Only valid for Win32 controllers using message-based input methods.
    # value: bool, eg: true; val_size: sizeof(bool)
    MouseLockFollow = 4

    # Deprecated
    # Dump all screenshots and actions
    # this option will || with MaaGlobalOptionEnum.Recording
    # value: bool, eg: true; val_size: sizeof(bool)
    # Recording = 5

    # Set the interpolation method used when resizing screenshots.
    # Value corresponds to cv::InterpolationFlags:
    #   INTER_NEAREST=0, INTER_LINEAR=1, INTER_CUBIC=2, INTER_AREA=3, INTER_LANCZOS4=4
    # value: int, eg: 3; val_size: sizeof(int)
    # default is 3 (INTER_AREA)
    ScreenshotResizeMethod = 6

    # Configure background managed key domain for Win32 controllers.
    # Must be set before connection. After setting, matching
    # ClickKey / LongPressKey / KeyDown / KeyUp
    # operations automatically route through the background guardian path.
    # Only supported by Win32 controllers; other controllers will fail.
    # value: int32_t array of virtual key codes; val_size: sizeof(int32_t) * count
    BackgroundManagedKeys = 7

    # Scale screenshot to fit a reference (width, height) using Unity Canvas
    # Scaler "Expand" semantics: scale = max(W / raw_width, H / raw_height),
    # applied uniformly so the source aspect ratio is preserved and both
    # output dimensions are >= the reference (W, H).
    # Mutually exclusive with ScreenshotTargetLongSide / ScreenshotTargetShortSide.
    # value: int32_t[2] = (width, height); val_size: sizeof(int32_t) * 2
    ScreenshotTargetExpand = 8


class MaaInferenceDeviceEnum(IntEnum):
    CPU = -2
    Auto = -1
    # and more gpu id or flag...


class MaaInferenceExecutionProviderEnum(IntEnum):
    # I don't recommend setting up MaaResOption_InferenceDevice in this case,
    # because you don't know which EP will be used on different user devices.
    Auto = 0

    # MaaResOption_InferenceDevice will not work.
    CPU = 1

    # MaaResOption_InferenceDevice will be used to set adapter id,
    # It's from Win32 API `EnumAdapters1`.
    DirectML = 2

    # Deprecated. MaaDeps no longer ships the CoreML execution provider. Use WebGPU.
    # The value is kept so existing callers still work. MaaResOption_InferenceDevice used to be a
    # coreml_flag from
    # https://github.com/microsoft/onnxruntime/blob/main/include/onnxruntime/core/providers/coreml/coreml_provider_factory.h
    CoreML = 3

    # MaaResOption_InferenceDevice will be used to set NVIDIA GPU ID
    # TODO!
    CUDA = 4

    # MaaResOption_InferenceDevice is the WebGPU device id. Auto uses device 0.
    # Shipped on Windows, Linux and macOS.
    WebGPU = 5

    # NCNN, only available when MaaFW is built with NCNN (Android only).
    # Setting it on other builds fails.
    # MaaResOption_InferenceDevice: CPU / Auto -> NCNN CPU; GPU is not supported yet, other values fail the loading.
    # Loads `<model stem>.ncnn.param/.ncnn.bin/.ncnn.json`, no fallback to onnxruntime.
    # Runs in fp32 by default, fp16 can be enabled per model in the "options" of the .ncnn.json.
    NCNN = 6

    # External inference backend extension configured via MaaResOptionEnum.InferenceBackend.
    External = 7


class MaaResOptionEnum(IntEnum):
    Invalid = 0

    # Use the specified inference device.
    # Please set this option before loading the model.
    #
    # value: MaaInferenceDevice, eg: 0; val_size: sizeof(MaaInferenceDevice)
    # default value is MaaInferenceDevice_Auto
    InferenceDevice = 1

    # Use the specified inference execution provider
    # Please set this option before loading the model.
    #
    # value: MaaInferenceExecutionProvider, eg: 0; val_size: sizeof(MaaInferenceExecutionProvider)
    # default value is MaaInferenceExecutionProvider_Auto
    InferenceExecutionProvider = 2

    # UTF-8 JSON configuration for the optional WeChatOCR engine (Windows x64).
    # Must be set before any Resource.post_* call. Resource.clear() resets it.
    WeChatOCR = 3

    # External inference backend id used with MaaInferenceExecutionProviderEnum.External.
    # Please set this option before loading the model.
    #
    # value: utf-8 string bytes; val_size: string byte length
    InferenceBackend = 4


MaaAdbScreencapMethod = ctypes.c_uint64


class MaaAdbScreencapMethodEnum(IntEnum):
    """
    Adb screencap method flags.

    Use bitwise OR to set the methods you need.
    MaaFramework will test all provided methods and use the fastest available one.

    Default: All methods except RawByNetcat, MinicapDirect, MinicapStream

    Note: MinicapDirect and MinicapStream use lossy JPEG encoding, which may
    significantly reduce template matching accuracy. Not recommended.

    | Method                | Speed      | Compatibility | Encoding | Notes                             |
    |-----------------------|------------|---------------|----------|-----------------------------------|
    | EncodeToFileAndPull   | Slow       | High          | Lossless |                                   |
    | Encode                | Slow       | High          | Lossless |                                   |
    | RawWithGzip           | Medium     | High          | Lossless |                                   |
    | RawByNetcat           | Fast       | Low           | Lossless |                                   |
    | MinicapDirect         | Fast       | Low           | Lossy    |                                   |
    | MinicapStream         | Very Fast  | Low           | Lossy    |                                   |
    | EmulatorExtras        | Very Fast  | Low           | Lossless | Emulators only: MuMu 12, LDPlayer 9, AVD, Androws, ModAVD |
    """

    Null = 0

    EncodeToFileAndPull = 1
    Encode = 1 << 1
    RawWithGzip = 1 << 2
    RawByNetcat = 1 << 3
    MinicapDirect = 1 << 4
    MinicapStream = 1 << 5
    EmulatorExtras = 1 << 6

    All = ~Null
    Default = All & (~RawByNetcat) & (~MinicapDirect) & (~MinicapStream)


MaaAdbInputMethod = ctypes.c_uint64


class MaaAdbInputMethodEnum(IntEnum):
    """
    Adb input method flags.

    Use bitwise OR to set the methods you need.
    MaaFramework will select the first available method according to priority.

    Priority (high to low): EmulatorExtras > Maatouch > MinitouchAndAdbKey > AdbShell

    Default: All methods except EmulatorExtras

    | Method               | Speed | Compatibility | Notes                                 |
    |----------------------|-------|---------------|---------------------------------------|
    | AdbShell             | Slow  | High          |                                       |
    | MinitouchAndAdbKey   | Fast  | Medium        | Key press still uses AdbShell         |
    | Maatouch             | Fast  | Medium        |                                       |
    | EmulatorExtras       | Fast  | Low           | Emulators only: MuMu 12, Androws, ModAVD       |
    """

    Null = 0

    AdbShell = 1
    MinitouchAndAdbKey = 1 << 1
    Maatouch = 1 << 2
    EmulatorExtras = 1 << 3

    All = ~Null
    Default = All & (~EmulatorExtras)


MaaWin32ScreencapMethod = ctypes.c_uint64


class MaaWin32ScreencapMethodEnum(IntEnum):
    """
    Win32 screencap method flags.

    Use bitwise OR to set the methods you need.
    MaaFramework will test all provided methods and use the fastest available one.

    No default value. Client should choose one as default.

    Predefined combinations:
    - Foreground: DXGI_DesktopDup_Window | ScreenDC
    - Background: FramePool | PrintWindow

    Different applications use different rendering methods, there is no universal solution.

    | Method                 | Speed     | Compat | Admin | Bg | Notes                           |
    |------------------------|-----------|--------|-------|----|---------------------------------|
    | GDI                    | Fast      | Medium | No    | No |                                 |
    | FramePool              | Very Fast | Medium | No    | Yes| Requires Windows 10 1903+       |
    | DXGI_DesktopDup        | Very Fast | Low    | No    | No | Desktop duplication (fullscreen)|
    | DXGI_DesktopDup_Window | Very Fast | Low    | No    | No | Desktop duplication then crop   |
    | PrintWindow            | Medium    | Medium | No    | Yes|                                 |
    | ScreenDC               | Fast      | High   | No    | No |                                 |

    Note: FramePool and PrintWindow support pseudo-minimize. Other methods still fail
    when the target window is minimized.
    """

    Null = 0

    GDI = 1
    FramePool = 1 << 1
    DXGI_DesktopDup = 1 << 2
    DXGI_DesktopDup_Window = 1 << 3
    PrintWindow = 1 << 4
    ScreenDC = 1 << 5
    All = ~Null
    Foreground = DXGI_DesktopDup_Window | ScreenDC
    Background = FramePool | PrintWindow


MaaWin32InputMethod = ctypes.c_uint64


class MaaWin32InputMethodEnum(IntEnum):
    """
    Win32 input method.

    No bitwise OR, select ONE method only.

    No default value. Client should choose one as default.

    Different applications process input differently, there is no universal solution.

    | Method                   | Compat | Admin | Seize Mouse | Bg | Notes                                 |
    |--------------------------|--------|-------|-------------|----|---------------------------------------|
    | Seize                    | High   | No    | Yes         | No |                                       |
    | SendMessage              | Medium | Maybe | No          | Yes|                                       |
    | PostMessage              | Medium | Maybe | No          | Yes|                                       |
    | LegacyEvent              | Low    | No    | Yes         | No |                                       |
    | PostThreadMessage        | Low    | Maybe | No          | Yes|                                       |
    | SendMessageWithCursorPos | Medium | Maybe | Briefly     | Yes| Moves cursor to target, then restores |
    | PostMessageWithCursorPos | Medium | Maybe | Briefly     | Yes| Moves cursor to target, then restores |
    | SendMessageWithWindowPos | Medium | Maybe | No          | Yes| Moves window to align w/ cursor, rest.|
    | PostMessageWithWindowPos | Medium | Maybe | No          | Yes| Moves window to align w/ cursor, rest.|
    | Interception             | Medium | Yes   | No          | No | Driver-level input injection via Interception driver |
    | AnchoredTouch            | Medium | Maybe | No          | Yes| Injects synthetic touch points, never moves the cursor |

    Note:
    - Admin rights mainly depend on the target application's privilege level.
      If the target runs as admin, MaaFramework should also run as admin for compatibility.
    - "WithCursorPos" methods briefly move the cursor to target position, send message,
      then restore cursor position. This "briefly" seizes the mouse but won't block user operations.
    - "WithWindowPos" methods briefly move the window so the target aligns with the current cursor
      position, send message, then restore the window position. The cursor is not moved.
    - "AnchoredTouch" injects synthetic touch points, the target window receives WM_POINTER messages.
      The target window is briefly raised to topmost while the target point is occluded.
      Mouse only, select another method for keyboard input.
    """

    Null = 0

    Seize = 1
    SendMessage = 1 << 1
    PostMessage = 1 << 2
    LegacyEvent = 1 << 3
    PostThreadMessage = 1 << 4
    SendMessageWithCursorPos = 1 << 5
    PostMessageWithCursorPos = 1 << 6
    SendMessageWithWindowPos = 1 << 7
    PostMessageWithWindowPos = 1 << 8
    Interception = 1 << 9
    AnchoredTouch = 1 << 10


MaaMacOSScreencapMethod = ctypes.c_uint64


class MaaMacOSScreencapMethodEnum(IntEnum):
    """
    MacOS screencap method.

    No bitwise OR, select ONE method only.

    No default value. Client should choose one as default.

    | Method          | Speed     | Compatibility | Background Support | Notes                  |
    |-----------------|-----------|---------------|--------------------|------------------------|
    | ScreenCaptureKit| Very Fast | High          | Yes                | Requires macOS 12.3+   |
    """

    Null = 0

    ScreenCaptureKit = 1


MaaMacOSInputMethod = ctypes.c_uint64


class MaaMacOSInputMethodEnum(IntEnum):
    """
    MacOS input method.

    No bitwise OR, select ONE method only.

    No default value. Client should choose one as default.

    | Method      | Compatibility | Background Support | Notes                                   |
    |-------------|---------------|--------------------|-----------------------------------------|
    | GlobalEvent | High          | No                 | Global event injection                  |
    | PostToPid   | Medium        | Yes                | Post event to specific PID              |
    | Gesture     | Experimental  | Yes                | Native iOS app gestures; contact 0 only |
    """

    Null = 0

    GlobalEvent = 1
    PostToPid = 1 << 1
    Gesture = 1 << 2


MaaLinuxScreencapMethod = ctypes.c_uint64


class MaaLinuxScreencapMethodEnum(IntEnum):
    """
    Linux screencap method.

    No bitwise OR, select ONE method only.

    No default value. Client should choose one as default.

    | Method          | Description                                                       |
    |-----------------|-------------------------------------------------------------------|
    | Wlr             | Screencap using `wlr-screencopy-unstable-v1` protocol (deprecated upstream, prefer ExtImage) |
    | ExtImage        | Screencap using `ext-image-copy-capture-v1` protocol              |
    | PipeWire        | Screencap using PipeWire                                          |
    | Weston          | Output capture using the privileged `weston_capture_v1` protocol  |
    """

    Null = 0

    Wlr = 1
    ExtImage = 1 << 1
    PipeWire = 1 << 2
    Weston = 1 << 3


MaaLinuxInputMethod = ctypes.c_uint64


class MaaLinuxInputMethodEnum(IntEnum):
    """
    Linux input method.

    No bitwise OR, select ONE method only.

    No default value. Client should choose one as default.

    | Method          | Description                                                                               |
    |-----------------|-------------------------------------------------------------------------------------------|
    | Wlr             | Input using `virtual-keyboard-unstable-v1` and `wlr-virtual-pointer-unstable-v1` protocol |
    | UInput          | Input using `/dev/uinput`                                                                 |
    | Libei           | Input using libei (EIS socket, e.g. the one provided by gamescope)                        |
    """

    Null = 0

    Wlr = 1
    UInput = 1 << 1
    Libei = 1 << 2


MaaBrowserConnectionMode = ctypes.c_int32


class MaaBrowserConnectionModeEnum(IntEnum):
    Attach = 0
    Launch = 1
    Endpoint = 2


class MaaBrowserConnection(ctypes.Structure):
    _fields_ = [
        ("mode", MaaBrowserConnectionMode),
        ("user_data_dir", ctypes.c_char_p),
        ("endpoint", ctypes.c_char_p),
        ("url", ctypes.c_char_p),
        ("executable", ctypes.c_char_p),
        ("headless", MaaBool),
        ("width", ctypes.c_int32),
        ("height", ctypes.c_int32),
    ]


@dataclass(frozen=True)
class BrowserConnection:
    """Attach uses user_data_dir, Endpoint uses endpoint, and Launch requires a URL."""

    mode: MaaBrowserConnectionModeEnum = MaaBrowserConnectionModeEnum.Attach
    user_data_dir: str = ""
    endpoint: str = ""
    url: str = ""
    executable: str = ""
    headless: bool = False
    width: int = 0
    height: int = 0

    def _to_native(self) -> MaaBrowserConnection:
        strings = (self.user_data_dir, self.endpoint, self.url, self.executable)
        if any(not isinstance(s, str) or "\0" in s for s in strings):
            raise ValueError("Browser connection strings must be UTF-8 without NUL")
        if not isinstance(self.headless, bool) or any(type(n) is not int or not 0 <= n <= 16384 for n in (self.width, self.height)):
            raise ValueError("Invalid browser launch settings")
        return MaaBrowserConnection(
            MaaBrowserConnectionModeEnum(self.mode), *(s.encode() for s in strings), self.headless, self.width, self.height
        )


MaaBrowserInputMethod = ctypes.c_uint64


class MaaBrowserInputMethodEnum(IntEnum):
    Mouse = 1
    Touch = 2
    Default = Mouse


MaaIOSConnectionMethod = ctypes.c_int32


class MaaIOSConnectionMethodEnum(IntEnum):
    Auto = 0
    USB = 1
    WiFi = 2


MaaIOSScreencapMethod = ctypes.c_uint64


class MaaIOSScreencapMethodEnum(IntEnum):
    """
    iOS screencap method flags.

    Use bitwise OR to select the permitted backends. Video frames are preferred
    when Stream is enabled; ScreenshotService provides a lossless RPC fallback.
    Stream alone has no screenshot fallback. ScreenshotService alone starts no
    video session or background video decoder. Stream carries lossy HEVC video.

    Default: All methods. Reported availability describes supported backends,
    not a guarantee that every connected device/DDI exposes both services.
    """

    Null = 0

    Stream = 1
    ScreenshotService = 1 << 1

    All = ~Null
    Default = All


MaaHarmonyOSScreencapMethod = ctypes.c_uint64


class MaaHarmonyOSScreencapMethodEnum(IntEnum):
    """HarmonyOS HDC capture flags; SnapshotDisplayAndRecv has fallback priority."""

    Null = 0
    SnapshotDisplayAndRecv = 1
    ScreenCap = 1 << 1
    All = SnapshotDisplayAndRecv | ScreenCap
    Default = All


MaaHarmonyOSInputMethod = ctypes.c_uint64


class MaaHarmonyOSInputMethodEnum(IntEnum):
    """HarmonyOS HDC Shell input flags; independent down/up primitives are unsupported."""

    Null = 0
    HdcShell = 1
    All = HdcShell
    Default = HdcShell


# No bitwise OR, just set it
MaaGamepadType = ctypes.c_uint64


class MaaGamepadTypeEnum(IntEnum):
    """
    Virtual gamepad type for GamepadController (Windows only).

    No bitwise OR, select ONE type only.

    Requires ViGEm Bus Driver to be installed.

    | Type        | Description                           |
    |-------------|---------------------------------------|
    | Xbox360     | Microsoft Xbox 360 Controller (wired) |
    | DualShock4  | Sony DualShock 4 Controller (wired)   |
    """

    Xbox360 = 0
    DualShock4 = 1


class MaaGamepadButtonEnum(IntEnum):
    """
    Gamepad button flags (XUSB protocol values).

    Use bitwise OR to combine multiple buttons.
    DS4 face buttons are aliases to Xbox face buttons.
    """

    # D-pad
    DPAD_UP = 0x0001
    DPAD_DOWN = 0x0002
    DPAD_LEFT = 0x0004
    DPAD_RIGHT = 0x0008

    # Control buttons
    START = 0x0010
    BACK = 0x0020
    LEFT_THUMB = 0x0040  # L3
    RIGHT_THUMB = 0x0080  # R3

    # Shoulder buttons
    LB = 0x0100  # Left Bumper / L1
    RB = 0x0200  # Right Bumper / R1

    # Guide button
    GUIDE = 0x0400

    # Face buttons (Xbox layout)
    A = 0x1000
    B = 0x2000
    X = 0x4000
    Y = 0x8000

    # DS4 face buttons (aliases to Xbox buttons)
    CROSS = A
    CIRCLE = B
    SQUARE = X
    TRIANGLE = Y
    L1 = LB
    R1 = RB
    L3 = LEFT_THUMB
    R3 = RIGHT_THUMB
    OPTIONS = START
    SHARE = BACK

    # DS4 special buttons (unique values)
    PS = 0x10000
    TOUCHPAD = 0x20000


class MaaGamepadContactEnum(IntEnum):
    """
    Gamepad contact (analog stick or trigger) mapping for touch_down/touch_move/touch_up.
    """

    LEFT_STICK = 0  # x: -32768~32767, y: -32768~32767
    RIGHT_STICK = 1  # x: -32768~32767, y: -32768~32767
    LEFT_TRIGGER = 2  # pressure: 0~255
    RIGHT_TRIGGER = 3  # pressure: 0~255


MaaControllerFeature = ctypes.c_uint64


# Use bitwise OR to set the features you need
class MaaControllerFeatureEnum(IntEnum):
    Null = 0

    UseMouseDownAndUpInsteadOfClick = 1
    UseKeyboardDownAndUpInsteadOfClick = 1 << 1


FUNCTYPE = ctypes.WINFUNCTYPE if (platform.system() == "Windows") else ctypes.CFUNCTYPE

MaaEventCallback = FUNCTYPE(None, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p)

MaaCustomRecognitionCallback = FUNCTYPE(
    MaaBool,  # return value
    MaaContextHandle,  # context
    MaaTaskId,  # task_id
    ctypes.c_char_p,  # node_name
    ctypes.c_char_p,  # custom_recognition_name
    ctypes.c_char_p,  # custom_recognition_param
    MaaImageBufferHandle,  # image
    MaaRectHandle,  # roi
    ctypes.c_void_p,  # trans_arg
    MaaRectHandle,  # [out] out_box
    MaaStringBufferHandle,  # [out] out_detail
)

MaaCustomActionCallback = FUNCTYPE(
    MaaBool,  # return value
    MaaContextHandle,  # context
    MaaTaskId,  # task_id
    ctypes.c_char_p,  # node_name
    ctypes.c_char_p,  # custom_action_name
    ctypes.c_char_p,  #
    MaaRecoId,  # reco_id
    MaaRectHandle,  # box
    ctypes.c_void_p,  # trans_arg
)


MaaToolkitAdbDeviceListHandle = ctypes.c_void_p
MaaToolkitAdbDeviceHandle = ctypes.c_void_p
MaaToolkitBrowserPageListHandle = ctypes.c_void_p
MaaToolkitBrowserPageHandle = ctypes.c_void_p
MaaToolkitHarmonyOSDeviceListHandle = ctypes.c_void_p
MaaToolkitHarmonyOSDeviceHandle = ctypes.c_void_p
MaaToolkitDesktopWindowListHandle = ctypes.c_void_p
MaaToolkitDesktopWindowHandle = ctypes.c_void_p
MaaToolkitWin32ChildSessionHandle = ctypes.c_void_p

MaaToolkitGamescopeInstanceListHandle = ctypes.c_void_p
MaaToolkitGamescopeInstanceHandle = ctypes.c_void_p

MaaMacOSPermission = ctypes.c_int32

MaaToolkitPortalHelperHandle = ctypes.c_void_p


class MaaMacOSPermissionEnum(IntEnum):
    ScreenCapture = 1
    Accessibility = 2


MaaAgentClientHandle = ctypes.c_void_p


class MaaCustomControllerCallbacks(ctypes.Structure):
    ABI_VERSION = 1

    ConnectFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_void_p,
    )
    ConnectedFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_void_p,
    )
    RequestUuidFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_void_p,
        MaaStringBufferHandle,
    )
    GetFeaturesFunc = FUNCTYPE(
        MaaControllerFeature,
        ctypes.c_void_p,
    )
    StartAppFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_char_p,
        ctypes.c_void_p,
    )
    StopAppFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_char_p,
        ctypes.c_void_p,
    )
    ScreencapFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_void_p,
        MaaImageBufferHandle,
    )
    ClickFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    SwipeFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    TouchDownFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    TouchMoveFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    TouchUpFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    ClickKeyFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    InputTextFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_char_p,
        ctypes.c_void_p,
    )
    KeyDownFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    KeyUpFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    ScrollFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    RelativeMoveFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_int32,
        ctypes.c_int32,
        ctypes.c_void_p,
    )
    ShellFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_char_p,
        ctypes.c_int64,
        ctypes.c_void_p,
        MaaStringBufferHandle,
    )
    InactiveFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_void_p,
    )
    GetInfoFunc = FUNCTYPE(
        MaaBool,
        ctypes.c_void_p,
        MaaStringBufferHandle,
    )
    _fields_ = [
        ("connect", ConnectFunc),
        ("connected", ConnectedFunc),
        ("request_uuid", RequestUuidFunc),
        ("get_features", GetFeaturesFunc),
        ("start_app", StartAppFunc),
        ("stop_app", StopAppFunc),
        ("screencap", ScreencapFunc),
        ("click", ClickFunc),
        ("swipe", SwipeFunc),
        ("touch_down", TouchDownFunc),
        ("touch_move", TouchMoveFunc),
        ("touch_up", TouchUpFunc),
        ("click_key", ClickKeyFunc),
        ("input_text", InputTextFunc),
        ("key_down", KeyDownFunc),
        ("key_up", KeyUpFunc),
        ("scroll", ScrollFunc),
        ("relative_move", RelativeMoveFunc),
        ("shell", ShellFunc),
        ("inactive", InactiveFunc),
        ("get_info", GetInfoFunc),
    ]


class Status:
    _status: MaaStatusEnum

    def __init__(self, status: Union[MaaStatus, MaaStatusEnum, int]):
        if isinstance(status, MaaStatus):
            self._status = MaaStatusEnum(status.value)
        elif isinstance(status, MaaStatusEnum):
            self._status = status
        else:
            self._status = MaaStatusEnum(status)

    @property
    def done(self) -> bool:
        return self._status in (MaaStatusEnum.succeeded, MaaStatusEnum.failed, MaaStatusEnum.cancelled)

    @property
    def succeeded(self) -> bool:
        return self._status == MaaStatusEnum.succeeded

    @property
    def failed(self) -> bool:
        return self._status == MaaStatusEnum.failed

    @property
    def cancelled(self) -> bool:
        return self._status == MaaStatusEnum.cancelled

    @property
    def pending(self) -> bool:
        return self._status == MaaStatusEnum.pending

    @property
    def running(self) -> bool:
        return self._status == MaaStatusEnum.running


@dataclass
class Point:
    x: int = 0
    y: int = 0

    def __add__(
        self,
        other: Union[
            "Point",
            tuple[int, int],
            list[int],
        ],
    ) -> "Point":
        values = list(other)
        if len(values) != 2:
            raise TypeError(f"Cannot add {type(other).__name__} to Point")
        return Point(
            self.x + values[0],
            self.y + values[1],
        )

    def __iter__(self) -> Iterator[int]:
        yield self.x
        yield self.y

    def __getitem__(self, key: int) -> int:
        return list(self)[key]


@dataclass
class Rect:
    x: int = 0
    y: int = 0
    w: int = 0
    h: int = 0

    def __add__(
        self,
        other: Union[
            "Rect",
            tuple[int, int, int, int],
            list[int],
        ],
    ) -> "Rect":
        values = list(other)
        if len(values) != 4:
            raise TypeError(f"Cannot add {type(other).__name__} to Rect")
        return Rect(
            self.x + values[0],
            self.y + values[1],
            self.w + values[2],
            self.h + values[3],
        )

    def __iter__(self) -> Iterator[int]:
        yield self.x
        yield self.y
        yield self.w
        yield self.h

    def __getitem__(self, key: int) -> int:
        return list(self)[key]


PointType = Union[
    Point,
    list[int],
    numpy.ndarray,
    tuple[int, int],
]

RectType = Union[
    Rect,
    list[int],
    numpy.ndarray,
    tuple[int, int, int, int],
]


class AlgorithmEnum(StrEnum):
    DirectHit = "DirectHit"
    TemplateMatch = "TemplateMatch"
    FeatureMatch = "FeatureMatch"
    ColorMatch = "ColorMatch"
    OCR = "OCR"
    NeuralNetworkClassify = "NeuralNetworkClassify"
    NeuralNetworkDetect = "NeuralNetworkDetect"
    And = "And"
    Or = "Or"
    Custom = "Custom"


class ActionEnum(StrEnum):
    DoNothing = "DoNothing"
    Click = "Click"
    LongPress = "LongPress"
    Swipe = "Swipe"
    MultiSwipe = "MultiSwipe"
    ClickKey = "ClickKey"
    LongPressKey = "LongPressKey"
    InputText = "InputText"
    BindTarget = "BindTarget"
    StartApp = "StartApp"
    StopApp = "StopApp"
    Scroll = "Scroll"
    TouchDown = "TouchDown"
    TouchMove = "TouchMove"
    TouchUp = "TouchUp"
    KeyDown = "KeyDown"
    KeyUp = "KeyUp"
    StopTask = "StopTask"
    Command = "Command"
    Shell = "Shell"
    Custom = "Custom"


@dataclass
class BoxAndScoreResult:
    box: Rect
    score: float


TemplateMatchResult = BoxAndScoreResult


@dataclass
class BoxAndCountResult:
    box: Rect
    count: int


FeatureMatchResult = BoxAndCountResult
ColorMatchResult = BoxAndCountResult


@dataclass
class OCRResult(BoxAndScoreResult):
    text: str


@dataclass
class NeuralNetworkResult(BoxAndScoreResult):
    cls_index: int
    label: str
    box: Rect
    score: float


NeuralNetworkClassifyResult = NeuralNetworkResult
NeuralNetworkDetectResult = NeuralNetworkResult


@dataclass
class CustomRecognitionResult:
    box: Rect
    detail: Union[str, dict[str, Any]]


@dataclass
class AndRecognitionResult:
    """And 算法识别结果，包含所有子识别的完整详情"""

    sub_results: list["RecognitionDetail"]


@dataclass
class OrRecognitionResult:
    """Or 算法识别结果，包含已执行子识别的完整详情"""

    sub_results: list["RecognitionDetail"]


RecognitionResult = Union[
    TemplateMatchResult,
    FeatureMatchResult,
    ColorMatchResult,
    OCRResult,
    NeuralNetworkClassifyResult,
    NeuralNetworkDetectResult,
    AndRecognitionResult,
    OrRecognitionResult,
    CustomRecognitionResult,
]

AlgorithmResultDict = {
    AlgorithmEnum.DirectHit: None,
    AlgorithmEnum.TemplateMatch: TemplateMatchResult,
    AlgorithmEnum.FeatureMatch: FeatureMatchResult,
    AlgorithmEnum.ColorMatch: ColorMatchResult,
    AlgorithmEnum.OCR: OCRResult,
    AlgorithmEnum.NeuralNetworkClassify: NeuralNetworkClassifyResult,
    AlgorithmEnum.NeuralNetworkDetect: NeuralNetworkDetectResult,
    AlgorithmEnum.And: AndRecognitionResult,
    AlgorithmEnum.Or: OrRecognitionResult,
    AlgorithmEnum.Custom: CustomRecognitionResult,
}


@dataclass
class RecognitionDetail:
    reco_id: int
    name: str
    algorithm: Union[AlgorithmEnum, str]
    hit: bool
    box: Optional[Rect]

    all_results: list[RecognitionResult]
    filtered_results: list[RecognitionResult]
    best_result: Optional[RecognitionResult]

    raw_detail: dict[str, Any]
    raw_image: numpy.ndarray  # available when enabled and retained by the image cache
    draw_images: list[numpy.ndarray]  # available when enabled and retained by the image cache


@dataclass
class ClickActionResult:
    point: Point
    contact: int
    pressure: int


@dataclass
class LongPressActionResult:
    point: Point
    duration: int
    contact: int
    pressure: int


@dataclass
class SwipeActionResult:
    begin: Point
    end: list[Point]
    end_hold: list[int]
    duration: list[int]
    only_hover: bool
    starting: int
    contact: int
    pressure: int


@dataclass
class MultiSwipeActionResult:
    swipes: list[SwipeActionResult]


@dataclass
class ClickKeyActionResult:
    keycode: list[int]


@dataclass
class LongPressKeyActionResult:
    keycode: list[int]
    duration: int


@dataclass
class InputTextActionResult:
    text: str


@dataclass
class BindTargetActionResult:
    win32: dict[str, str]
    bind_timeout: int


@dataclass
class AppActionResult:
    package: str


@dataclass
class ScrollActionResult:
    point: Point
    dx: int
    dy: int


@dataclass
class TouchActionResult:
    contact: int
    point: Point
    pressure: int


@dataclass
class ShellActionResult:
    cmd: str
    shell_timeout: int
    success: bool
    output: str


ActionResult = Union[
    ClickActionResult,
    LongPressActionResult,
    SwipeActionResult,
    MultiSwipeActionResult,
    ClickKeyActionResult,
    LongPressKeyActionResult,
    InputTextActionResult,
    BindTargetActionResult,
    AppActionResult,
    ScrollActionResult,
    TouchActionResult,
    ShellActionResult,
    None,
]

ActionResultDict = {
    ActionEnum.DoNothing: None,
    ActionEnum.Click: ClickActionResult,
    ActionEnum.LongPress: LongPressActionResult,
    ActionEnum.Swipe: SwipeActionResult,
    ActionEnum.MultiSwipe: MultiSwipeActionResult,
    ActionEnum.ClickKey: ClickKeyActionResult,
    ActionEnum.LongPressKey: LongPressKeyActionResult,
    ActionEnum.InputText: InputTextActionResult,
    ActionEnum.BindTarget: BindTargetActionResult,
    ActionEnum.StartApp: AppActionResult,
    ActionEnum.StopApp: AppActionResult,
    ActionEnum.Scroll: ScrollActionResult,
    ActionEnum.TouchDown: TouchActionResult,
    ActionEnum.TouchMove: TouchActionResult,
    ActionEnum.TouchUp: TouchActionResult,
    ActionEnum.KeyDown: ClickKeyActionResult,
    ActionEnum.KeyUp: ClickKeyActionResult,
    ActionEnum.StopTask: None,
    ActionEnum.Command: None,
    ActionEnum.Shell: ShellActionResult,
    ActionEnum.Custom: None,
}


@dataclass
class ActionDetail:
    action_id: int
    name: str
    action: Union[ActionEnum, str]
    box: Rect
    success: bool
    result: Optional[ActionResult]
    raw_detail: dict[str, Any]


@dataclass
class WaitFreezesDetail:
    wf_id: int
    name: str
    phase: str
    success: bool
    elapsed_ms: int
    reco_id_list: list[int]
    roi: Rect


@dataclass
class NodeDetail:
    node_id: int
    name: str
    recognition: Optional[RecognitionDetail]
    action: Optional[ActionDetail]
    completed: bool


class TaskDetail:
    """任务详情 / Task detail

    nodes 属性为惰性加载，仅在首次访问时才通过 IPC 获取各节点详情并缓存结果。
    The nodes property is lazily loaded: node details are fetched via IPC
    only on the first access and cached thereafter.

    Attributes:
        task_id: 任务 ID / Task ID
        entry: 入口节点名 / Entry node name
        node_id_list: 节点 ID 列表（轻量，无 IPC 开销）/ Node ID list (lightweight, no IPC cost)
        status: 任务状态 / Task status
        nodes: 节点详情列表（惰性加载）/ Node detail list (lazily loaded)
    """

    __slots__ = (
        "task_id",
        "entry",
        "node_id_list",
        "status",
        "_node_detail_func",
        "_nodes",
    )

    def __init__(
        self,
        task_id: int,
        entry: str,
        node_id_list: list[int],
        status: "Status",
        node_detail_func: Optional[Callable[[int], Optional["NodeDetail"]]] = None,
    ):
        self.task_id = task_id
        self.entry = entry
        self.node_id_list = node_id_list
        self.status = status
        self._node_detail_func = node_detail_func
        self._nodes: Optional[list[NodeDetail]] = None

    @property
    def nodes(self) -> list[NodeDetail]:
        if self._nodes is None:
            if self._node_detail_func is not None:
                nodes: list[NodeDetail] = []
                for nid in self.node_id_list:
                    node = self._node_detail_func(nid)
                    if node is None:
                        raise RuntimeError(f"Failed to get node detail: {nid}")
                    nodes.append(node)
                self._nodes = nodes
            else:
                self._nodes = []
        return self._nodes

    def __repr__(self) -> str:
        return (
            f"TaskDetail(task_id={self.task_id}, entry={self.entry!r}, "
            f"node_id_list={self.node_id_list}, status={self.status})"
        )


class LoggingLevelEnum(IntEnum):
    Off = 0
    Fatal = 1
    Error = 2
    Warn = 3
    Info = 4
    Debug = 5
    Trace = 6
    All = 7
