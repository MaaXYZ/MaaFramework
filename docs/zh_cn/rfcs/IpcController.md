# RFC · IPC 控制器与随包分发的 Controller Provider

通用 UI 和 Tasker 在主会话运行。Windows 分身的调用顺序是**打开子会话并启动 Provider → 创建 IPC 控制器 → 按现有流程连接并绑定 Tasker**。[控制器接口](../../../include/MaaFramework/Instance/MaaController.h) · [子会话接口](../../../include/MaaToolkit/Win32ChildSession/MaaToolkitWin32ChildSession.h) · [English](../../en_us/rfcs/IpcController.md)

## 通用 UI 怎么调用

以下片段在 UI 的工作线程中执行，`tasker` 是 UI 已持有的 Tasker。

```c
#include <stddef.h>
#include <MaaFramework/MaaAPI.h>
#include <MaaToolkit/MaaToolkitAPI.h>

MaaStringBuffer* connection = MaaStringBufferCreate();
MaaToolkitWin32ChildSession* session = MaaToolkitWin32ChildSessionStartProvider(connection);
MaaController* ctrl = session ? MaaIpcControllerCreate(MaaStringBufferGet(connection)) : NULL;
MaaStringBufferDestroy(connection);

if (ctrl) {
    MaaCtrlId id = MaaControllerPostConnection(ctrl);
    if (MaaControllerWait(ctrl, id) == MaaStatus_Succeeded) {
        MaaTaskerBindController(tasker, ctrl);
    }
}
```

| 新接口 | 调用约定 |
| --- | --- |
| `MaaToolkitWin32ChildSessionStartProvider(connection)` | 用户选择 Windows 分身后调用。Toolkit 打开当前账户的 RDP 子会话，在其中启动随包的 `MaaControllerProvider.exe`。Provider 开始监听后，函数将连接串写入调用方分配的缓冲区，返回会话句柄。失败时返回 `NULL`，清空输出并释放本次启动的资源。 |
| `MaaIpcControllerCreate(connection)` | 复制连接串并返回普通 `MaaController*`，格式错误则返回 `NULL`。实际连接沿用 `MaaControllerPostConnection` / `MaaControllerWait`。握手失败或设备未就绪时，`Wait` 返回 `MaaStatus_Failed`。队列、识别和坐标换算仍由主会话的 MaaFW 处理。 |
| `MaaToolkitWin32ChildSessionDestroy(session)` | 停止该句柄启动的 Provider，断开子桌面并释放句柄。子会话中用户打开的应用保持运行。下次启动可重新连接 Toolkit 自己留下且能确认归属的已断开会话。遇到其他使用者占用的会话时启动失败。 |

UI 在任务结束并销毁或改绑 Tasker 后，先 `MaaControllerDestroy(ctrl)`，再销毁会话句柄。连接或绑定失败时也按此顺序释放已取得的句柄。已有外部 Provider 只涉及控制器的生命周期。

## Windows release

Windows release 和对应的 NuGet 运行时包包含 `bin/MaaControllerProvider.exe`、同架构的 `MaaIpcControlUnit.dll`、`MaaWin32ControlUnit.dll` 和运行依赖。Toolkit 从自身所在目录定位 EXE，资源作者和通用 UI 都可以直接使用解压后的包。Provider 在子会话内加载现有 Win32 后端，以该会话的桌面为截图和输入目标。应用可以事先在子桌面打开，也可在连接成功后通过现有 `MaaControllerPostStartApp` 启动。[Win32 ControlUnit](../../../include/MaaControlUnit/Win32ControlUnitAPI.h)

March7thAssistant 已用本机 RDP 子会话分离两个桌面的输入，并按会话 ID 启动程序。Toolkit 在一次启动调用中处理这两步，以及 Windows 首次启用子会话所需的系统授权。用户取消或 Windows 不支持时按启动失败处理。[March7thAssistant 的会话内启动](https://github.com/moesnow/March7thAssistant/blob/4f54dd23624a45b7a735d27a7e5842f9765761a8/utils/desktop_twin.py#L263-L280) · [Windows Child Sessions](https://learn.microsoft.com/en-us/windows/win32/termserv/child-sessions)

Windows 可能在主桌面弹出两个不同的窗口。首次启用子会话时，在 UAC 窗口确认授权。如果随后出现 Windows 安全中心的登录提示，在该窗口验证当前 Windows 账户。UI 应在后台线程等待启动结果，让用户能够完成登录。

如果登录主桌面后才启用子会话，Windows 在重新连接时可能再次要求密码。保存工作并注销主账户，再用账户密码登录，通常可以恢复子会话的自动登录。连续执行多个任务时可复用同一个会话句柄和控制器，最后再统一释放。[Windows 子会话的自动登录条件](https://learn.microsoft.com/en-us/windows/win32/termserv/child-sessions)

托管 Windows CI 在 runner 的交互桌面启动安装包里的 Provider，通过截图像素验证测试窗口收到鼠标点击、空格键和完整的 `Maa42中文`。在登录前已启用子会话的机器上，将 `MAAFW_BINARY_PATH` 指向安装包的 `bin` 目录，运行以下命令可通过真实 RDP 执行同一组操作。RDP 用例还会检查主桌面鼠标位置，并在重连后核对原窗口的状态。[IPC 测试](../../../test/python/test_ipc_controller.py)

```powershell
$env:MAA_TEST_WIN32_CHILD_SESSION = "1"
python test/python/test_ipc_controller.py BundledProviderTest.test_click_on_child_desktop
```

## 连接其他 Provider

Provider 始终监听，控制器始终连接。Provider 绑定本机回环端口后交付一份 UTF-8 JSON 连接串，例如 `{"endpoint":"tcp://127.0.0.1:49321","token":"<token>"}`。端口由系统分配，随机令牌仅在本次启动有效。在 Windows 分身中，Toolkit 把整串返回给 UI。独立运行 EXE 时，标准输出的第一行给启动方同样的连接串，诊断输出走标准错误。启动方应将连接串作为凭据处理。随包 EXE 为一次控制连接服务，连接结束后退出。

未来手机上的 Provider 也可交付同一格式。以已授权的 Android USB 设备为例，PC 用 `adb -s SERIAL forward tcp:0 tcp:<手机监听端口>` 建立转发，将连接串的端口改为 ADB 返回的 PC 端口，保留令牌，直接调用 `MaaIpcControllerCreate`。结束后移除本次转发。PI V2 后续可增加 `{"name":"Desktop","type":"Ipc"}` 这一类控制器条目，启动本机分身或选择现有设备由通用 UI 负责。

## Provider 协议 v1

两端复用 MaaAgent 的 ZeroMQ PAIR、`_req_id` / `_resp_id` 和图像帧格式。控制器发出 `connect`，Provider 检查版本和令牌，成功时返回设备 UUID 和现有 `MaaControllerFeature` 位掩码的十进制字符串。一条连接对应一个设备。[MaaAgent 收发接口](../../../source/include/MaaAgent/Transceiver.h) · [ControlUnit 接口](../../../include/MaaControlUnit/ControlUnitAPI.h)

```jsonl
{"_ControlRequest":1,"_req_id":1,"op":"connect","args":{"version":1,"token":"<token>"}}
{"_ControlResponse":1,"_resp_id":1,"ok":true,"result":{"uuid":"device-1","features":"1"}}
```

随后控制器按顺序请求设备操作。`screencap` 通过 MaaAgent 的 `_ImageHeader` 和原始 BGR8 像素返回截图，`result.image` 引用该帧的 UUID。点击、触点、键盘、文本和 `start_app` 沿用对应 ControlUnit 的操作名和参数语义。输入坐标使用原图像素。成功的输入返回 `ok: true` 和空的 `result`，不支持的操作返回 `ok: false`。断线时主端将未完成操作标为失败，Provider 释放按住的键和触点。已发出的输入不会自动重试。

Windows Provider 的 `stop_app` 接受可执行文件名，例如 `notepad.exe`，并停止 Provider 所在 Windows 会话中与之匹配的进程。
