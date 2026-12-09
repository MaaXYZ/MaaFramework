# RFC · IPC Controller and bundled Controller Provider

The general-purpose UI and Tasker run in the main session. The Windows flow is **open the child session and start the Provider → create the IPC controller → connect and bind it to the Tasker as usual**. [Controller API](../../../include/MaaFramework/Instance/MaaController.h) · [Child session API](../../../include/MaaToolkit/Win32ChildSession/MaaToolkitWin32ChildSession.h) · [简体中文](../../zh_cn/rfcs/IpcController.md)

## Calling from a UI

Run this fragment on a UI worker thread. The UI already owns `tasker`.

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

| New API | Contract |
| --- | --- |
| `MaaToolkitWin32ChildSessionStartProvider(connection)` | Call when the user selects a Windows child desktop. Toolkit opens an RDP child session for the current account and launches the bundled `MaaControllerProvider.exe` inside it. Once the Provider is listening, the function writes its connection string to the caller's buffer and returns the session handle. On failure it returns `NULL`, clears the output and releases resources acquired during startup. |
| `MaaIpcControllerCreate(connection)` | Copies the connection string and returns an ordinary `MaaController*`, or `NULL` for a malformed string. Connect with the existing `MaaControllerPostConnection` / `MaaControllerWait`. `Wait` returns `MaaStatus_Failed` if the handshake fails or the device is unavailable. The main session's MaaFW handles queuing, recognition and coordinate transforms. |
| `MaaToolkitWin32ChildSessionDestroy(session)` | Stops the Provider launched by this handle, disconnects the child desktop and releases the handle. Applications opened by the user in the session stay running. On the next start, Toolkit may reattach to a disconnected session it can verify as its own. Startup fails if another client owns the active session. |

After tasks finish and the UI destroys or rebinds the Tasker, it calls `MaaControllerDestroy(ctrl)` and then destroys the session handle. If connecting or binding fails, release the handles obtained in the same order. Attaching to an existing external Provider only involves the controller's lifetime.

## Windows release

The Windows release and its NuGet runtime package include `bin/MaaControllerProvider.exe`, the matching `MaaIpcControlUnit.dll` and `MaaWin32ControlUnit.dll`, and their runtime dependencies. Toolkit locates the executable alongside its own library. Resource authors and UI developers can use the extracted package directly. The Provider loads the existing Win32 backend in the child session and uses that desktop for capture and input. An application can already be open there or can be launched after connection with the existing `MaaControllerPostStartApp`. [Win32 ControlUnit](../../../include/MaaControlUnit/Win32ControlUnitAPI.h)

March7thAssistant uses a loopback RDP child session to separate desktop input and launches programs by session ID. Toolkit handles both steps in the startup call, including any Windows authorization needed to enable child sessions for the first time. Cancellation by the user or missing Windows support results in startup failure. [March7thAssistant session launcher](https://github.com/moesnow/March7thAssistant/blob/4f54dd23624a45b7a735d27a7e5842f9765761a8/utils/desktop_twin.py#L263-L280) · [Windows Child Sessions](https://learn.microsoft.com/en-us/windows/win32/termserv/child-sessions)

Windows can show two separate prompts on the main desktop. Approve the UAC prompt to enable child sessions on first use. If Windows Security then requests credentials, sign in to the current Windows account in that dialog. The UI should wait for startup on a worker thread so the user can complete sign-in.

If child sessions were enabled after sign-in to the main desktop, Windows may prompt again on reconnection. Saving your work, signing out of the main account and signing back in with its password normally allows Windows to sign in to child sessions automatically. Reuse the same session handle and controller across consecutive tasks, then release them after the last task. [Windows child session sign-in conditions](https://learn.microsoft.com/en-us/windows/win32/termserv/child-sessions)

Hosted Windows CI runs the installed Provider on the runner's interactive desktop. It checks screenshot pixels after a click, a Space key press and the entry of `Maa42中文` in a test window. On a machine where child sessions were enabled before sign-in, run the same interactions through RDP with the commands below. The RDP test also checks the main desktop's cursor and confirms the original window's state after reconnecting. Set `MAAFW_BINARY_PATH` to the installed `bin` directory. [IPC tests](../../../test/python/test_ipc_controller.py)

```powershell
$env:MAA_TEST_WIN32_CHILD_SESSION = "1"
python test/python/test_ipc_controller.py BundledProviderTest.test_click_on_child_desktop
```

## Connecting to other Providers

The Provider always listens and the controller always connects. Once bound to a loopback port, the Provider supplies a UTF-8 JSON connection string such as `{"endpoint":"tcp://127.0.0.1:49321","token":"<token>"}`. The OS allocates the port. The random token is valid for this launch only. For a Windows child desktop, Toolkit passes the whole string to the UI. When run standalone, the executable writes the same connection string to the first line of standard output and diagnostics to standard error. The launcher should treat the string as a credential. The bundled executable serves one control connection and exits when that connection ends.

A future phone Provider can supply the same format. For an authorized Android USB device, the PC can run `adb -s SERIAL forward tcp:0 tcp:<phone listening port>`, substitute the PC port returned by ADB into the string, keep the token and call `MaaIpcControllerCreate` directly. Remove that forward when finished. A future PI V2 controller entry could take the form `{"name":"Desktop","type":"Ipc"}`. The UI handles starting a local child desktop or selecting an existing device.

## Provider protocol v1

The peers reuse MaaAgent's ZeroMQ PAIR transport, `_req_id` / `_resp_id` and image framing. The controller sends `connect`. The Provider checks the version and token, then returns its device UUID and the existing `MaaControllerFeature` mask as a decimal string. One connection serves one device. [MaaAgent transport](../../../source/include/MaaAgent/Transceiver.h) · [ControlUnit interface](../../../include/MaaControlUnit/ControlUnitAPI.h)

```jsonl
{"_ControlRequest":1,"_req_id":1,"op":"connect","args":{"version":1,"token":"<token>"}}
{"_ControlResponse":1,"_resp_id":1,"ok":true,"result":{"uuid":"device-1","features":"1"}}
```

The controller then requests device operations in order. For `screencap`, the Provider sends MaaAgent's `_ImageHeader` and raw BGR8 pixels and references the frame UUID in `result.image`. Click, touch, keyboard, text and `start_app` use the corresponding ControlUnit operation names and argument semantics. Screen coordinates are raw image pixels. Successful input returns `ok: true` with an empty `result`. An unsupported operation returns `ok: false`. On disconnect the host fails pending operations and the Provider releases held keys and contacts. Inputs already sent are never replayed automatically.

For the Windows Provider, `stop_app` takes an executable name, such as `notepad.exe`, and stops matching processes in the Provider's own Windows session.
