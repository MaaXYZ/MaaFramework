# RFC · IPC 控制器与 Controller Provider

**评审草案。** 供通用 UI、语言绑定、资源项目和设备端开发者评审。接口名称及消息格式均为提案。两种语言共用一份 C 接口声明。[评审头文件](../../rfcs/ipc-controller/api.h) · [English](../../en_us/rfcs/IpcController.md)

## 两端各自持有什么

- **`IpcController`** 是 MaaFramework 内置的控制器。UI 在 PC 上持有普通 `MaaController*`，绑定本地 Tasker 和 Resource。任务排队、`Post / Wait / Status`、识别、截图缩放和坐标换算都在 PC 端完成。
- **`ControllerProvider`** 是提供截图和输入的端点，SDK 句柄为 `MaaControllerProvider*`。一个本机进程、Windows 子会话程序或手机 App 中的服务都能承担这个角色。它在目标一侧选择设备或窗口，执行操作并返回实际结果。一个连接对应一个控制器和一个设备。
- **启动器**决定如何启动或找到 Provider。普通子进程可由 UI 启动，Windows 分身可用 MaaToolkit，手机则可由用户在设备上打开 App。Provider 可以和项目的自定义 MaaAgent 同时使用，各有自己的连接。

```mermaid
flowchart LR
    UI["通用 UI / Tasker"] --> C["IpcController"]
    C <-->|"设备请求 / 截图"| P["ControllerProvider"]
    P --> B["本会话内的 Win32 ControlUnit 或手机后端"]
    UI -.->|"MaaToolkit · Windows"| P
```

`RemoteController` 已用于 MaaAgentServer 中的代理，供自定义动作回调主进程的 Controller。这里的线协议对齐同步的 `ControlUnitAPI`。传输复用 MaaAgent 的 ZeroMQ PAIR、请求编号和图像格式，设备协议独立版本化。[既有 RemoteController](../../../source/MaaAgentServer/RemoteInstance/RemoteController.h) · [ControlUnit 接口](../../../include/MaaControlUnit/ControlUnitAPI.h) · [MaaAgent 收发接口](../../../source/include/MaaAgent/Transceiver.h)

## 创建、连接和释放

1. 一端以 `listen` 创建端点，获得可交给另一端的**连接描述**。另一端使用该描述以 `connect` 建立传输。控制器和 Provider 均可监听。监听方在创建或启动函数返回前完成绑定，动态分配的端口此时即可读取。
2. UI 调用现有 `MaaControllerPostConnection` 并等待成功，然后按常规流程调用 `MaaTaskerBindController`。握手和远端设备的 `connect` 均成功才算连接成功。任务和输入坐标沿用本地 Controller 的语义。
3. UI 等待相关任务结束，将 Tasker 绑定到另一个可用控制器或销毁 Tasker，然后调用 `MaaControllerDestroy`。这会结束本次控制连接。独立设备服务、用户打开的应用以及 Windows 会话各有自己的生命周期。重新连接时创建新控制器，使用新的连接描述。

接口中的 JSON 均为 UTF-8 对象。`connection_json` 支持以下字段。

| 字段 | 约定 |
| --- | --- |
| `mode` | 必填，`listen` 或 `connect`。只决定谁先准备端点。设备操作始终由控制器发往 Provider。 |
| `endpoint` | 必填。v1 支持本机回环 TCP，例如 `tcp://127.0.0.1:*`，星号只用于监听并分配空闲端口。支持本地套接字的平台也可使用 `ipc://` 绝对路径。跨设备使用已授权的转发通道，见手机示例。 |
| `token` | 监听端为每次连接生成不可预测的随机值。连接端从监听方取得它，在握手时出示。凭据只用于本次连接，通过受信渠道交付。日志、PI 清单及设备信息均应隐去它。 |
| `timeout_ms` | 可选的本端等待时间，默认 10000 ms，取正整数。控制器从 `PostConnection` 开始等待对端。拨号的 Provider 从 `Start` 开始等待握手，监听的 Provider 可一直等待用户连接。带执行时长或超时参数的调用在该时长之外获得此通信余量。 |

`MaaIpcControllerCreate` 和 `MaaControllerProviderStart` 使用相同的描述格式。`listen` 要求调用方提供已分配的 `MaaStringBuffer`，成功时写入形如 `{"mode":"connect","endpoint":"tcp://127.0.0.1:49321","token":"<token>"}` 的描述。`connect` 可将此输出传 `NULL`。无效配置或绑定失败返回 `NULL` / `false`，并清空已有输出。`MaaControllerWait` 给出连接操作的终态。`MaaControllerGetInfo` 提供 `type: "ipc"`、当前能力 `ipc.operations` 和 `ipc.features`、最近错误 `ipc.last_error`（`code`、`message`），以及已连接时的后端信息对象 `provider`。失败后仍可在本机读取最近错误。

### PC 启动本地 Provider

```c
MaaStringBuffer* peer = MaaStringBufferCreate();
MaaController* ctrl = MaaIpcControllerCreate(
    "{\"mode\":\"listen\",\"endpoint\":\"tcp://127.0.0.1:*\"}", peer);
```

UI 检查 `ctrl` 后，把 `peer` 的内容交给要启动的 Provider。以下调用在 UI 工作线程中完成。绑定层应返回控制器对象和可交付的连接描述，将 C 缓冲区的拷贝和释放封装起来。UI 在交付完成后销毁 `peer`。启动或连接失败时，UI 释放本次创建的控制器和自己启动的进程。

```c
MaaCtrlId id = MaaControllerPostConnection(ctrl);
if (MaaControllerWait(ctrl, id) == MaaStatus_Succeeded) {
    MaaTaskerBindController(tasker, ctrl);
}
```

### PC 控制手机上已运行的 Provider

1. Android App 在已有设备授权范围内提供截图或输入。在手机上以 `{"mode":"listen","endpoint":"tcp://127.0.0.1:27183"}` 启动 Provider，并将本次连接描述通过受信渠道交给用户的 PC。例如，用户点「连接 PC」后，App 可以显示供 PC 扫描的一次性连接二维码。
2. 使用已授权的 USB 设备时，PC 执行 `adb -s SERIAL forward tcp:0 tcp:27183`。ADB 返回分配的 **PC 端口**。UI 将连接描述中的 `endpoint` 改为 `tcp://127.0.0.1:<PC 端口>`，保留其 `token`。
3. PC 将改好的描述传给 `MaaIpcControllerCreate`，再调用 `PostConnection`。结束后移除本次转发 `adb -s SERIAL forward --remove tcp:<PC 端口>`。手机 App 可以为下一次连接发出新描述。

也可使用项目已有的认证加密隧道提供回环端点。设备协议中的地址与设备 UUID 分开，端口变化后仍可识别同一设备。手机上的屏幕捕获与输入权限由设备端应用负责。

## Provider 开发接口

C 端复用 `MaaCustomControllerCallbacks`。`MaaControllerProviderCreate` 接收回调表、用户上下文、`MAA_CUSTOM_CONTROLLER_ABI_VERSION` 和调用方表大小，与 `MaaCustomControllerCreateV2` 采用相同的前缀拷贝约定。函数和上下文应保持有效直到 `Destroy` 返回。`connect`、`connected`、`request_uuid` 和 `get_features` 为必需回调，其他槽位按支持的操作提供。Provider SDK 提供现有 `MaaBuffer` 接口，回调只在调用期间借用输出缓冲区。持有按键或触点的后端应实现 `inactive` 并释放输入。[现有回调表](../../../include/MaaFramework/Instance/MaaCustomController.h)

下面是由 UI 启动的 Provider 的入口示例。调用方从环境中取得 `connect` 描述。手机 App 监听时则给 `Start` 传入输出缓冲区，先把描述交给 PC，再在后台线程 `Join`。

```c
#include <stddef.h>
#include "api.h"

MaaStatus serve_device(const MaaCustomControllerCallbacks* callbacks, void* device, const char* connection_json)
{
    MaaControllerProvider* provider = MaaControllerProviderCreate(
        callbacks, device, MAA_CUSTOM_CONTROLLER_ABI_VERSION, sizeof(*callbacks));
    if (!provider) {
        return MaaStatus_Failed;
    }
    MaaStatus status = MaaStatus_Failed;
    if (MaaControllerProviderStart(provider, connection_json, NULL)) {
        status = MaaControllerProviderJoin(provider);
    }
    MaaControllerProviderDestroy(provider);
    return status;
}
```

- `Start` 完成端点准备后返回，设备回调在收到控制器请求时执行。同一设备的操作按顺序执行。`RequestStop` 可在回调中调用。`Join` 和 `Destroy` 应从回调以外的线程调用。`Join` 等待在途回调退出，正常关闭、主动停止、连接故障分别返回 `Succeeded`、`Cancelled`、`Failed`。`Destroy` 可请求停止并等待回调结束。`Join` 后可用同一 Provider 重新 `Start`，新连接使用新凭据。
- `MaaControllerProviderSetBindTargetCallback` 在 `Start` 前注册可选的 `bind_target`。回调收到现有 `BindTargetParam` 的 JSON 和本次调用有效的取消查询函数。Win32 Provider 在自己的会话内找窗口。原生 ControlUnit 可用 SDK 适配器把这些回调委托给已有后端。其他语言也可以直接实现以下消息。[窗口选择参数](../../../include/MaaControlUnit/BindTargetParam.h)
- 建议框架随 Windows 包提供 `MaaControllerProvider.exe --backend Win32`。这个通用启动程序从 `MAA_CONTROLLER_CONNECTION` 取连接描述，加载现有 `MaaWin32ControlUnit`，初始目标为子会话桌面，可用 `BindTarget` 选择窗口。采用这一后端的项目只需配置启动方式。手机 App 可嵌入同一 SDK，对接平台 API 或现有 Android Native ControlUnit。两端都可以仅分发实际使用的后端。[Win32 工厂](../../../include/MaaControlUnit/Win32ControlUnitAPI.h) · [Android Native 工厂](../../../include/MaaControlUnit/AndroidNativeControlUnitAPI.h)

## 设备协议 v1

两端共用一条双向 ZMQ PAIR 连接。每个 JSON 对象占一条 UTF-8 消息。请求使用 `_ControlRequest: 1`、正整数 `_req_id`、`op` 和对象 `args`。应答使用 `_ControlResponse: 1`、对应的 `_resp_id`、`ok`、对象 `result` 和 `error`。成功时 `error` 为空，失败时 `result` 为空，`error` 包含稳定的 `code` 和可读的 `message`。v1 对端忽略不认识的附加字段和能力声明，收到不支持的操作则回复 `unsupported`。线上的请求编号只用于匹配消息，UI 继续使用本机的 `MaaCtrlId`。

| 操作 | 结果与约定 |
| --- | --- |
| `hello` | 拨号端先发，`args` 带 `protocol: "maa.control-unit"`、整数 `version: 1`、`role`（`controller` / `provider`）及本次 `token`。监听端核验后回复 `protocol`、`version` 及自身的相反角色。握手失败即结束本次连接。 |
| `connect` | 握手后由控制器发起。成功结果含非空设备 `uuid`、`operations`（当前支持的可选操作名数组）和 `features`（现有 64 位 `MaaControllerFeature` 位掩码的十进制字符串）。`connected` 返回布尔字段 `connected`，表示后端是否仍可用。`get_info` 返回后端信息对象，无额外信息时返回 `{}`。二者为标准查询。 |
| `screencap` | Provider 连续发送 `_ImageHeader: 1` 的 JSON 头和一条紧密排列的原始像素消息，再发成功应答，`result.image` 引用图像 UUID。v1 格式为 `CV_8UC3` 的 BGR8，头含 `uuid`、正整数 `rows` 和 `cols`、`type: 16`、字节数 `size`。接收方验证 `size == rows * cols * 3` 和实际长度，拒绝超出本端限制的帧。 |
| 输入 | `click(x,y)`、`swipe(x1,y1,x2,y2,duration)`、`touch_down` 和 `touch_move(contact,x,y,pressure)`、`touch_up(contact)`、`click_key`、`key_down` 和 `key_up(key)`、`input_text(text)`、`scroll(dx,dy)`、`relative_move(dx,dy)`。同组操作共用括号内的 `args` 字段，时长为毫秒。屏幕触点使用原图左上角为原点的像素，按键码和触点编号沿用设备语义。主端按 `features` 选择直接点击或按下/抬起，并遵循 `NoScalingTouchPoints`。 |
| 目标和应用 | `start_app` 和 `stop_app(intent)`、`bind_target(target)` 以及 `shell(cmd,timeout)` 均按能力提供。`target` 使用现有选择器对象。切换成功返回当前 `operations` 和 `features`，主端清空旧图像并重新取得尺寸。`shell` 回 `result.output` 字符串。普通成功输入及应用操作回 `{}`。 |
| `cancel`、`inactive`、`close` | 同一连接同时至多有一个设备操作。`cancel` 可在等待中另发，以 `args.request_id` 指定待取消请求。应答表示已收到取消请求，原操作给出最终结果。`inactive` 释放当前输入，无状态后端可直接返回成功。`close` 结束本次服务。断链或超时后主端使在途请求失败，结束连接。Provider 检测到断链或服务结束时释放已持有的输入。新连接从握手开始，已发出的输入不自动重放。 |

例如一个 Provider 可以返回 `{"uuid":"phone-1","operations":["screencap","touch_down","touch_move","touch_up"],"features":"1"}`。应答中的 `operations` 必须足以执行已声明的 `features`。输入能力不足应回 `unsupported`。其余标准错误码包括 `invalid_argument`、`auth_failed`、`version_mismatch`、`failed` 和 `cancelled`。超时或断链由本端报告 `timeout` 或 `disconnected`。此时一次已经送达的输入可能已经生效。

```jsonl
{"_ControlRequest":1,"_req_id":42,"op":"touch_up","args":{"contact":0}}
{"_ControlResponse":1,"_resp_id":42,"ok":true,"result":{},"error":{}}
```

## PI V2 客户端

新增拟议类型 `Ipc`。下例是 `interface.json` 中的 `controller` 片段。必填的 `ipc.launch` 取 `Local`、`Win32ChildSession` 或 `Attach`。前两者要求 `child_exec`，`child_args` 为可选的参数数组，路径解析和工作目录沿用 PI 的 Agent 子进程约定。UI 以监听模式创建控制器，把连接描述放入本次子进程的 `MAA_CONTROLLER_CONNECTION` 环境变量。`Attach` 由 UI 在运行时取得已有 Provider 的连接描述。此模式不接受 `child_exec` 或 `child_args`。对 PI 快捷键，Provider 可通过 `get_info.keycode_type` 声明沿用的 PI 键码表，如 `Win32` 或 `Adb`。UI 在连接后按该表转换快捷键，未知键表时禁用名称转换。[PI 子进程和快捷键约定](../3.3-ProjectInterfaceV2协议.md)

```json
{
    "controller": [
        {
            "name": "WindowsTwin",
            "type": "Ipc",
            "ipc": {
                "launch": "Win32ChildSession",
                "child_exec": "./bin/MaaControllerProvider.exe",
                "child_args": ["--backend", "Win32"]
            }
        },
        {
            "name": "Phone",
            "type": "Ipc",
            "ipc": { "launch": "Attach" }
        }
    ]
}
```

## MaaToolkit · Windows 子会话

`MaaToolkitWin32ChildSession` 管理当前 Windows 账户的本地交互式子会话，适用于任意桌面程序。它可以独立于 Provider 使用。UI 创建句柄时可传入一个窗口作为 Toolkit 预览窗口的 owner，该窗口应在句柄生命周期内有效。

March7thAssistant 用 Windows RDP 控件的 `ConnectToChildSession` 连接子会话，再用任务计划程序按会话 ID 启动进程。这里建议由 Toolkit 持有该连接。设备端 DLL 由子会话内的 Provider 调用，主会话的 UI 通过 IPC 获取截图、发送输入。子桌面接收这些输入，用户可以继续在主桌面操作。[March7thAssistant 的 RDP 控件](https://github.com/moesnow/March7thAssistant/blob/4f54dd23624a45b7a735d27a7e5842f9765761a8/app/tools/rdp_control.py#L55-L85) · [会话内启动进程](https://github.com/moesnow/March7thAssistant/blob/4f54dd23624a45b7a735d27a7e5842f9765761a8/utils/desktop_twin.py#L263-L280)

| UI 操作 | Toolkit 接口与语义 |
| --- | --- |
| 显示可用性 | `Create` 创建管理句柄，`GetInfo` 输出 `supported`、`enabled`、`state`（`idle`、`opening`、`active` 或 `disconnected`）和最近的 `last_error`（操作 ID、错误码、消息）。Windows 功能不可用、缺少权限或被占用时可显示具体原因。非 Windows 平台的 `Create` 返回 `NULL`。 |
| 启用、打开、重连 | UI 明确选择后调用 `PostEnable` 开启持久的系统设置。`PostOpen(session, NULL)` 创建新的子会话，由系统处理登录。成功后 `GetInfo` 提供不透明 `resume_key`。传该键可重连到已断开的同一会话，Toolkit 重新校验账户和登录实例。已有其他使用者时返回 `busy`。 |
| 启动程序 | `PostLaunch` 接受 `{"executable":"C:/Maa/bin/MaaControllerProvider.exe","args":["--backend","Win32"],"cwd":"C:/Maa","env":{}}`。可执行文件和工作目录使用绝对路径，`args` 是独立参数，`env` 是叠加到子进程环境中的 UTF-8 字符串键值对。操作成功表示 Windows 已在目标会话启动进程，Provider 就绪以 `PostConnection` 成功为准。 |
| 预览和退出 | 登录后预览默认隐藏，`SetPreviewVisible` 切换可见性，隐藏时仍保持交互连接。`Destroy` 释放预览并断开，`PostLogoff` 才会注销经核验的会话并关闭其中的应用。意外断开时分身停止投递输入。 |

`Post*` 返回该句柄的操作 ID，`MaaInvalidId` 表示未受理。同一时间只执行一个会话变更。UI 可用 `Status` 轮询或在后台线程 `Wait`。`RequestCancel` 尝试取消指定操作，最终结果以 `Wait` 为准。已经生效的进程启动或注销不会回滚。销毁句柄前应等待进行中的操作结束。[Windows Child Sessions](https://learn.microsoft.com/en-us/windows/win32/termserv/child-sessions)

Windows UI 先 `GetInfo`，必要时经用户确认 `PostEnable`，再 `PostOpen`，每一步都等待成功。UI 可用 `PostLaunch` 打开目标应用，随后创建监听的 `IpcController`，把连接描述写入 Provider 进程的 `env.MAA_CONTROLLER_CONNECTION`，并在子会话中 `PostLaunch` 该进程。主会话随即调用 `MaaControllerPostConnection`，等待成功后 `MaaTaskerBindController`。需要选窗口时，Pipeline 用现有的 `BindTarget`，由 Provider 在子会话解析选择器。框架提供的启动程序在连接失败或结束后退出。

现有 Win32 后端的 `StopApp` 按进程名查找时会枚举全机进程。分身 Provider 只有在能将目标限定在自己会话内时才应提供这一操作，否则返回 `unsupported`，防止主桌面上的同名应用被关闭。[Win32 后端](../../../source/MaaWin32ControlUnit/Manager/Win32ControlUnitMgr.cpp)

## 评审重点

1. 对通用 UI，`Local`、`Win32ChildSession`、`Attach` 是否覆盖进程启动和外部设备接入？连接描述和控制器句柄的返回时机是否方便绑定层使用？
2. 对 Provider 作者，现有回调表加可选的 `BindTarget` 是否足够？手机端的能力声明、原始坐标和断线释放能否直接映射到目标平台？
3. 对 Windows UI，预览由 Toolkit 持有、显式注销以及可恢复的 `resume_key` 是否符合用户关闭和重新打开窗口时的预期？
