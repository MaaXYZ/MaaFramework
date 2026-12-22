module;

#include <MaaFramework/MaaAPI.h>

export module maa.core;

// MaaDef.h

export using ::MaaBool;
export using ::MaaSize;
export constexpr auto _MaaNullSize = MaaNullSize;

export using ::MaaId;
export using ::MaaCtrlId;
export using ::MaaResId;
export using ::MaaTaskId;
export using ::MaaRecoId;
export using ::MaaActId;
export using ::MaaNodeId;
export using ::MaaWfId;
export using ::MaaSinkId;
export constexpr auto _MaaInvalidId = MaaInvalidId;

export using ::MaaStringBuffer;
export using ::MaaImageBuffer;
export using ::MaaStringListBuffer;
export using ::MaaImageListBuffer;

export using ::MaaResource;
export using ::MaaController;
export using ::MaaTasker;
export using ::MaaContext;

export using ::MaaStatus;
export using ::MaaStatusEnum;

export using ::MaaLoggingLevel;
export using ::MaaLoggingLevelEnum;

export using ::MaaOption;
export using ::MaaOptionValue;
export using ::MaaOptionValueSize;

export using ::MaaGlobalOption;
export using ::MaaGlobalOptionEnum;
export constexpr auto _MaaGlobalOption_RecoImageRaw = MaaGlobalOption_RecoImageRaw;
export constexpr auto _MaaGlobalOption_RecoImageDraws = MaaGlobalOption_RecoImageDraws;
export constexpr auto _MaaGlobalOption_RecoImageCacheBytes = MaaGlobalOption_RecoImageCacheBytes;
export constexpr auto _MaaGlobalOption_CaptureConfig = MaaGlobalOption_CaptureConfig;

export using ::MaaResOption;
export using ::MaaResOptionEnum;
export constexpr auto _MaaResOption_WeChatOCR = MaaResOption_WeChatOCR;
export constexpr auto _MaaResOption_InferenceBackend = MaaResOption_InferenceBackend;
export using ::MaaInferenceDevice;
export using ::MaaInferenceDeviceEnum;
export using ::MaaInferenceExecutionProvider;
export using ::MaaInferenceExecutionProviderEnum;
export constexpr auto _MaaInferenceExecutionProvider_External = MaaInferenceExecutionProvider_External;

export using ::MaaCtrlOption;
export using ::MaaCtrlOptionEnum;

export using ::MaaTaskerOption;
export using ::MaaTaskerOptionEnum;

export using ::MaaAdbScreencapMethod;
export constexpr auto _MaaAdbScreencapMethod_EncodeToFileAndPull = MaaAdbScreencapMethod_EncodeToFileAndPull;
export constexpr auto _MaaAdbScreencapMethod_Encode = MaaAdbScreencapMethod_Encode;
export constexpr auto _MaaAdbScreencapMethod_RawWithGzip = MaaAdbScreencapMethod_RawWithGzip;
export constexpr auto _MaaAdbScreencapMethod_RawByNetcat = MaaAdbScreencapMethod_RawByNetcat;
export constexpr auto _MaaAdbScreencapMethod_MinicapDirect = MaaAdbScreencapMethod_MinicapDirect;
export constexpr auto _MaaAdbScreencapMethod_MinicapStream = MaaAdbScreencapMethod_MinicapStream;
export constexpr auto _MaaAdbScreencapMethod_EmulatorExtras = MaaAdbScreencapMethod_EmulatorExtras;
export constexpr auto _MaaAdbScreencapMethod_None = MaaAdbScreencapMethod_None;
export constexpr auto _MaaAdbScreencapMethod_All = MaaAdbScreencapMethod_All;
export constexpr auto _MaaAdbScreencapMethod_Default = MaaAdbScreencapMethod_Default;

export using ::MaaAdbInputMethod;
export constexpr auto _MaaAdbInputMethod_AdbShell = MaaAdbInputMethod_AdbShell;
export constexpr auto _MaaAdbInputMethod_MinitouchAndAdbKey = MaaAdbInputMethod_MinitouchAndAdbKey;
export constexpr auto _MaaAdbInputMethod_Maatouch = MaaAdbInputMethod_Maatouch;
export constexpr auto _MaaAdbInputMethod_EmulatorExtras = MaaAdbInputMethod_EmulatorExtras;
export constexpr auto _MaaAdbInputMethod_None = MaaAdbInputMethod_None;
export constexpr auto _MaaAdbInputMethod_All = MaaAdbInputMethod_All;
export constexpr auto _MaaAdbInputMethod_Default = MaaAdbInputMethod_Default;

export using ::MaaWin32ScreencapMethod;
export constexpr auto _MaaWin32ScreencapMethod_None = MaaWin32ScreencapMethod_None;
export constexpr auto _MaaWin32ScreencapMethod_GDI = MaaWin32ScreencapMethod_GDI;
export constexpr auto _MaaWin32ScreencapMethod_FramePool = MaaWin32ScreencapMethod_FramePool;
export constexpr auto _MaaWin32ScreencapMethod_DXGI_DesktopDup = MaaWin32ScreencapMethod_DXGI_DesktopDup;
export constexpr auto _MaaWin32ScreencapMethod_DXGI_DesktopDup_Window = MaaWin32ScreencapMethod_DXGI_DesktopDup_Window;
export constexpr auto _MaaWin32ScreencapMethod_PrintWindow = MaaWin32ScreencapMethod_PrintWindow;
export constexpr auto _MaaWin32ScreencapMethod_ScreenDC = MaaWin32ScreencapMethod_ScreenDC;
export constexpr auto _MaaWin32ScreencapMethod_All = MaaWin32ScreencapMethod_All;
export constexpr auto _MaaWin32ScreencapMethod_Foreground = MaaWin32ScreencapMethod_Foreground;
export constexpr auto _MaaWin32ScreencapMethod_Background = MaaWin32ScreencapMethod_Background;

export using ::MaaWin32InputMethod;
export constexpr auto _MaaWin32InputMethod_None = MaaWin32InputMethod_None;
export constexpr auto _MaaWin32InputMethod_Seize = MaaWin32InputMethod_Seize;
export constexpr auto _MaaWin32InputMethod_SendMessage = MaaWin32InputMethod_SendMessage;
export constexpr auto _MaaWin32InputMethod_PostMessage = MaaWin32InputMethod_PostMessage;
export constexpr auto _MaaWin32InputMethod_LegacyEvent = MaaWin32InputMethod_LegacyEvent;
export constexpr auto _MaaWin32InputMethod_PostThreadMessage = MaaWin32InputMethod_PostThreadMessage;
export constexpr auto _MaaWin32InputMethod_SendMessageWithCursorPos = MaaWin32InputMethod_SendMessageWithCursorPos;
export constexpr auto _MaaWin32InputMethod_PostMessageWithCursorPos = MaaWin32InputMethod_PostMessageWithCursorPos;
export constexpr auto _MaaWin32InputMethod_SendMessageWithWindowPos = MaaWin32InputMethod_SendMessageWithWindowPos;
export constexpr auto _MaaWin32InputMethod_PostMessageWithWindowPos = MaaWin32InputMethod_PostMessageWithWindowPos;
export constexpr auto _MaaWin32InputMethod_Interception = MaaWin32InputMethod_Interception;
export constexpr auto _MaaWin32InputMethod_AnchoredTouch = MaaWin32InputMethod_AnchoredTouch;

export using ::MaaMacOSScreencapMethod;
export constexpr auto _MaaMacOSScreencapMethod_None = MaaMacOSScreencapMethod_None;
export constexpr auto _MaaMacOSScreencapMethod_ScreenCaptureKit = MaaMacOSScreencapMethod_ScreenCaptureKit;

export using ::MaaMacOSInputMethod;
export constexpr auto _MaaMacOSInputMethod_None = MaaMacOSInputMethod_None;
export constexpr auto _MaaMacOSInputMethod_GlobalEvent = MaaMacOSInputMethod_GlobalEvent;
export constexpr auto _MaaMacOSInputMethod_PostToPid = MaaMacOSInputMethod_PostToPid;
export constexpr auto _MaaMacOSInputMethod_Gesture = MaaMacOSInputMethod_Gesture;

export using ::MaaBrowserConnectionMode;
export using ::MaaBrowserConnectionModeEnum;
export constexpr auto _MaaBrowserConnectionMode_Attach = MaaBrowserConnectionMode_Attach;
export constexpr auto _MaaBrowserConnectionMode_Launch = MaaBrowserConnectionMode_Launch;
export constexpr auto _MaaBrowserConnectionMode_Endpoint = MaaBrowserConnectionMode_Endpoint;
export using ::MaaBrowserInputMethod;
export using ::MaaBrowserConnection;
export constexpr auto _MaaBrowserInputMethod_None = MaaBrowserInputMethod_None;
export constexpr auto _MaaBrowserInputMethod_Default = MaaBrowserInputMethod_Default;
export constexpr auto _MaaBrowserInputMethod_Mouse = MaaBrowserInputMethod_Mouse;
export constexpr auto _MaaBrowserInputMethod_Touch = MaaBrowserInputMethod_Touch;

export using ::MaaIOSConnectionMethod;
export using ::MaaIOSConnectionMethodEnum;
export constexpr auto _MaaIOSConnectionMethod_Auto = MaaIOSConnectionMethod_Auto;
export constexpr auto _MaaIOSConnectionMethod_USB = MaaIOSConnectionMethod_USB;
export constexpr auto _MaaIOSConnectionMethod_WiFi = MaaIOSConnectionMethod_WiFi;
export using ::MaaIOSScreencapMethod;
export constexpr auto _MaaIOSScreencapMethod_None = MaaIOSScreencapMethod_None;
export constexpr auto _MaaIOSScreencapMethod_Stream = MaaIOSScreencapMethod_Stream;
export constexpr auto _MaaIOSScreencapMethod_ScreenshotService = MaaIOSScreencapMethod_ScreenshotService;
export constexpr auto _MaaIOSScreencapMethod_All = MaaIOSScreencapMethod_All;
export constexpr auto _MaaIOSScreencapMethod_Default = MaaIOSScreencapMethod_Default;

export using ::MaaHarmonyOSScreencapMethod;
export constexpr auto _MaaHarmonyOSScreencapMethod_None = MaaHarmonyOSScreencapMethod_None;
export constexpr auto _MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv = MaaHarmonyOSScreencapMethod_SnapshotDisplayAndRecv;
export constexpr auto _MaaHarmonyOSScreencapMethod_ScreenCap = MaaHarmonyOSScreencapMethod_ScreenCap;
export constexpr auto _MaaHarmonyOSScreencapMethod_All = MaaHarmonyOSScreencapMethod_All;
export constexpr auto _MaaHarmonyOSScreencapMethod_Default = MaaHarmonyOSScreencapMethod_Default;

export using ::MaaHarmonyOSInputMethod;
export constexpr auto _MaaHarmonyOSInputMethod_None = MaaHarmonyOSInputMethod_None;
export constexpr auto _MaaHarmonyOSInputMethod_HdcShell = MaaHarmonyOSInputMethod_HdcShell;
export constexpr auto _MaaHarmonyOSInputMethod_All = MaaHarmonyOSInputMethod_All;
export constexpr auto _MaaHarmonyOSInputMethod_Default = MaaHarmonyOSInputMethod_Default;

export using ::MaaGamepadType;
export constexpr auto _MaaGamepadType_Xbox360 = MaaGamepadType_Xbox360;
export constexpr auto _MaaGamepadType_DualShock4 = MaaGamepadType_DualShock4;

export using ::MaaControllerFeature;
export constexpr auto _MaaControllerFeature_None = MaaControllerFeature_None;
export constexpr auto _MaaControllerFeature_UseMouseDownAndUpInsteadOfClick = MaaControllerFeature_UseMouseDownAndUpInsteadOfClick;
export constexpr auto _MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick = MaaControllerFeature_UseKeyboardDownAndUpInsteadOfClick;

export using ::MaaRect;

export using ::MaaNotificationCallback;
export using ::MaaEventCallback;
export using ::MaaCustomRecognitionCallback;
export using ::MaaCustomActionCallback;

// Instance/MaaContext.h

export using ::MaaContextRunTask;
export using ::MaaContextRunRecognition;
export using ::MaaContextRunAction;
export using ::MaaContextRunRecognitionDirect;
export using ::MaaContextRunActionDirect;
export using ::MaaContextOverridePipeline;
export using ::MaaContextOverrideNext;
export using ::MaaContextOverrideImage;
export using ::MaaContextGetNodeData;
export using ::MaaContextGetTaskId;
export using ::MaaContextGetTasker;
export using ::MaaContextClone;
export using ::MaaContextSetAnchor;
export using ::MaaContextGetAnchor;
export using ::MaaContextGetHitCount;
export using ::MaaContextClearHitCount;
export using ::MaaContextWaitFreezes;

// Instance/MaaController.h

export using ::MaaCustomControllerCallbacks;
export using ::MaaAdbControllerCreate;
export using ::MaaWin32ControllerCreate;
export using ::MaaPlayCoverControllerCreate;
export using ::MaaMacOSControllerCreate;
export using ::MaaLinuxControllerCreate;
export using ::MaaBrowserControllerCreate;
export using ::MaaIOSControllerCreate;
export using ::MaaHarmonyOSControllerCreate;
export using ::MaaAndroidNativeControllerCreate;
export using ::MaaGamepadControllerCreate;
export using ::MaaCustomControllerCreate;
export using ::MaaCustomControllerCreateV2;
export using ::MaaCustomControllerCreateFromLibrary;
export using ::MaaIpcControllerCreate;
export using ::MaaDbgControllerCreate;
export using ::MaaRecordControllerCreate;
export using ::MaaReplayControllerCreate;
export using ::MaaWlRootsControllerCreate;
export using ::MaaKWinControllerCreate;
export using ::MaaControllerDestroy;
export using ::MaaControllerAddSink;
export using ::MaaControllerRemoveSink;
export using ::MaaControllerClearSinks;
export using ::MaaControllerSetOption;
export using ::MaaControllerPostConnection;
export using ::MaaControllerPostClick;
export using ::MaaControllerPostSwipe;
export using ::MaaControllerPostClickKey;
export using ::MaaControllerPostKeyDown;
export using ::MaaControllerPostKeyUp;
export using ::MaaControllerPostInputText;
export using ::MaaControllerPostStartApp;
export using ::MaaControllerPostStopApp;
export using ::MaaControllerPostTouchDown;
export using ::MaaControllerPostTouchMove;
export using ::MaaControllerPostTouchUp;
export using ::MaaControllerPostRelativeMove;
export using ::MaaControllerPostScreencap;
export using ::MaaControllerPostScroll;
export using ::MaaControllerPostShell;
export using ::MaaControllerPostInactive;
export using ::MaaControllerGetShellOutput;
export using ::MaaControllerStatus;
export using ::MaaControllerWait;
export using ::MaaControllerConnected;
export using ::MaaControllerCachedImage;
export using ::MaaControllerGetUuid;
export using ::MaaControllerGetResolution;
export using ::MaaControllerGetInfo;

// Instance/MaaCustomController.h

export constexpr auto _MaaCustomControllerAbiVersion = MAA_CUSTOM_CONTROLLER_ABI_VERSION;
export using ::MaaCustomControllerCallbacks;

// Instance/MaaResource.h

export using ::MaaResourceCreate;
export using ::MaaResourceDestroy;
export using ::MaaResourceAddSink;
export using ::MaaResourceRemoveSink;
export using ::MaaResourceClearSinks;
export using ::MaaResourceRegisterCustomRecognition;
export using ::MaaResourceUnregisterCustomRecognition;
export using ::MaaResourceClearCustomRecognition;
export using ::MaaResourceRegisterCustomAction;
export using ::MaaResourceUnregisterCustomAction;
export using ::MaaResourceClearCustomAction;
export using ::MaaResourcePostBundle;
export using ::MaaResourcePostOcrModel;
export using ::MaaResourcePostPipeline;
export using ::MaaResourcePostImage;
export using ::MaaResourceOverridePipeline;
export using ::MaaResourceOverrideNext;
export using ::MaaResourceOverrideImage;
export using ::MaaResourceGetNodeData;
export using ::MaaResourceClear;
export using ::MaaResourceStatus;
export using ::MaaResourceWait;
export using ::MaaResourceLoaded;
export using ::MaaResourceSetOption;
export using ::MaaResourceGetLoadDetail;
export using ::MaaResourceGetHash;
export using ::MaaResourceGetNodeList;
export using ::MaaResourceGetCustomRecognitionList;
export using ::MaaResourceGetCustomActionList;
export using ::MaaResourceGetDefaultRecognitionParam;
export using ::MaaResourceGetDefaultActionParam;

// Instance/MaaTasker.h

export using ::MaaTaskerCreate;
export using ::MaaTaskerDestroy;
export using ::MaaTaskerAddSink;
export using ::MaaTaskerRemoveSink;
export using ::MaaTaskerClearSinks;
export using ::MaaTaskerAddContextSink;
export using ::MaaTaskerRemoveContextSink;
export using ::MaaTaskerClearContextSinks;
export using ::MaaTaskerSetOption;
export using ::MaaTaskerBindResource;
export using ::MaaTaskerBindController;
export using ::MaaTaskerInited;
export using ::MaaTaskerPostTask;
export using ::MaaTaskerPostRecognition;
export using ::MaaTaskerPostAction;
export using ::MaaTaskerStatus;
export using ::MaaTaskerWait;
export using ::MaaTaskerRunning;
export using ::MaaTaskerPostStop;
export using ::MaaTaskerStopping;
export using ::MaaTaskerGetResource;
export using ::MaaTaskerGetController;
export using ::MaaTaskerClearCache;
export using ::MaaTaskerOverridePipeline;
export using ::MaaTaskerGetRecognitionImageStatus;
export using ::MaaTaskerGetRecognitionDetail;
export using ::MaaTaskerGetActionDetail;
export using ::MaaTaskerGetWaitFreezesDetail;
export using ::MaaTaskerGetNodeDetail;
export using ::MaaTaskerGetTaskDetail;
export using ::MaaTaskerGetLatestNode;

// Utility/MaaBuffer.h

export using ::MaaImageRawData;
export using ::MaaImageEncodedData;

export using ::MaaStringBufferCreate;
export using ::MaaStringBufferDestroy;
export using ::MaaStringBufferIsEmpty;
export using ::MaaStringBufferClear;
export using ::MaaStringBufferGet;
export using ::MaaStringBufferSize;
export using ::MaaStringBufferSet;
export using ::MaaStringBufferSetEx;
export using ::MaaStringListBufferCreate;
export using ::MaaStringListBufferDestroy;
export using ::MaaStringListBufferIsEmpty;
export using ::MaaStringListBufferSize;
export using ::MaaStringListBufferAt;
export using ::MaaStringListBufferAppend;
export using ::MaaStringListBufferRemove;
export using ::MaaStringListBufferClear;
export using ::MaaImageBufferCreate;
export using ::MaaImageBufferDestroy;
export using ::MaaImageBufferIsEmpty;
export using ::MaaImageBufferClear;
export using ::MaaImageBufferGetRawData;
export using ::MaaImageBufferWidth;
export using ::MaaImageBufferHeight;
export using ::MaaImageBufferChannels;
export using ::MaaImageBufferType;
export using ::MaaImageBufferSetRawData;
export using ::MaaImageBufferResize;
export using ::MaaImageBufferGetEncoded;
export using ::MaaImageBufferGetEncodedSize;
export using ::MaaImageBufferSetEncoded;
export using ::MaaImageListBufferCreate;
export using ::MaaImageListBufferDestroy;
export using ::MaaImageListBufferIsEmpty;
export using ::MaaImageListBufferSize;
export using ::MaaImageListBufferAt;
export using ::MaaImageListBufferAppend;
export using ::MaaImageListBufferRemove;
export using ::MaaImageListBufferClear;
export using ::MaaRectCreate;
export using ::MaaRectDestroy;
export using ::MaaRectGetX;
export using ::MaaRectGetY;
export using ::MaaRectGetW;
export using ::MaaRectGetH;
export using ::MaaRectSet;

// Global/MaaGlobal.h & Utility/MaaUtility.h

export using ::MaaVersion;
export using ::MaaGlobalSetOption;
export using ::MaaGlobalLoadPlugin;
export using ::MaaGlobalGetPluginList;
export using ::MaaGlobalFlushPlugins;
export using ::MaaGlobalShutdownPlugins;
