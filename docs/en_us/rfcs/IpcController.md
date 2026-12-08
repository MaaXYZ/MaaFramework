# RFC · IPC Controller and Controller Provider

**Draft for review** by general-purpose UI, language binding, resource project and device developers. The API names and wire format below are proposals. Both editions share one set of C declarations. [Review header](../../rfcs/ipc-controller/api.h) · [简体中文](../../zh_cn/rfcs/IpcController.md)

## What runs on each side

- **`IpcController`** is a built-in MaaFramework controller. The PC UI holds an ordinary `MaaController*` and uses it with its local Tasker and Resource. The host queues actions, implements `Post / Wait / Status`, runs recognition, scales screenshots and transforms coordinates.
- **`ControllerProvider`** is the endpoint that captures the screen and sends input on the target. Its SDK handle is `MaaControllerProvider*`. A local process, a program in a Windows child session, or a service in a phone app can all fill this role. It selects the device or window locally and reports the result of each operation. Each connection serves one controller and one device.
- **The launcher** decides how to start or locate the Provider. A UI can spawn a process, use MaaToolkit for a Windows child session, or let the user open an app on their phone. A project can use a Provider alongside its custom MaaAgent. Each gets its own connection.

```mermaid
flowchart LR
    UI["General-purpose UI / Tasker"] --> C["IpcController"]
    C <-->|"Device requests / screenshots"| P["ControllerProvider"]
    P --> B["Win32 ControlUnit in this session or phone backend"]
    UI -.->|"MaaToolkit · Windows"| P
```

MaaAgentServer already uses the name `RemoteController` for the proxy that lets custom actions call back into the host controller. The proposed wire operations follow the synchronous `ControlUnitAPI`. They reuse MaaAgent's ZeroMQ PAIR transport, request IDs and image framing. The device protocol has its own version. [Existing RemoteController](../../../source/MaaAgentServer/RemoteInstance/RemoteController.h) · [ControlUnit interface](../../../include/MaaControlUnit/ControlUnitAPI.h) · [MaaAgent transport](../../../source/include/MaaAgent/Transceiver.h)

## Creating, connecting and releasing a controller

1. One side sets `listen` and gets a **connection descriptor** for the peer. The other uses the descriptor to `connect`. Either role may listen. The listener binds before its create or start function returns, so the caller can read the allocated port immediately.
2. The UI calls `MaaControllerPostConnection`, waits for success and calls `MaaTaskerBindController` as usual. Success requires both a handshake and a successful `connect` on the device. Tasks and input coordinates follow existing controller semantics.
3. The UI waits for tasks using the controller to finish, binds the Tasker to another available controller or destroys the Tasker, then calls `MaaControllerDestroy`. This ends the control connection. An independent device service, a user-launched application and a Windows session each have their own lifetime. Reconnection uses a new controller and a fresh descriptor.

JSON arguments are UTF-8 objects. The fields of `connection_json` are as follows.

| Field | Contract |
| --- | --- |
| `mode` | Required. Either `listen` or `connect`. It determines who prepares the endpoint. The controller always sends device operations to the Provider. |
| `endpoint` | Required. v1 supports loopback TCP, e.g. `tcp://127.0.0.1:*`. The listener may use `*` to allocate a free port. Platforms with local sockets may also use an absolute `ipc://` path. Cross-device connections use an authorized tunnel, as in the phone example. |
| `token` | The listener generates an unpredictable random token for each connection. The dialer obtains it from the listener and presents it in the handshake. Deliver it over a trusted channel, use it for this connection only and omit it from logs, PI manifests and device info. |
| `timeout_ms` | Optional positive integer, defaults to 10000 ms locally. The controller starts waiting for the peer at `PostConnection`. A dialing Provider starts its handshake timeout at `Start`. A listening Provider can wait indefinitely for the user to connect. Calls with their own duration or timeout get this transport allowance in addition to that duration. |

`MaaIpcControllerCreate` and `MaaControllerProviderStart` accept the same descriptor format. For `listen` the caller provides an allocated `MaaStringBuffer`. On success it contains a descriptor such as `{"mode":"connect","endpoint":"tcp://127.0.0.1:49321","token":"<token>"}`. For `connect` the output can be `NULL`. Invalid configuration or a bind failure returns `NULL` / `false` and clears any supplied output. `MaaControllerWait` reports the connection operation's final status. `MaaControllerGetInfo` returns `type: "ipc"`, negotiated `ipc.operations` and `ipc.features`, the latest `ipc.last_error` (`code` and `message`) and, when connected, a `provider` object with the backend's information. The last error remains readable locally after failure.

### PC launches a local Provider

```c
MaaStringBuffer* peer = MaaStringBufferCreate();
MaaController* ctrl = MaaIpcControllerCreate(
    "{\"mode\":\"listen\",\"endpoint\":\"tcp://127.0.0.1:*\"}", peer);
```

After checking `ctrl`, the UI passes the contents of `peer` to the Provider it launches. The following calls run on a UI worker thread. A language binding should return the controller and the shareable descriptor, taking care of copying and freeing the C buffer. The UI destroys `peer` after handing off the descriptor. On launch or connection failure, it cleans up the controller and any process it started for this attempt.

```c
MaaCtrlId id = MaaControllerPostConnection(ctrl);
if (MaaControllerWait(ctrl, id) == MaaStatus_Succeeded) {
    MaaTaskerBindController(tasker, ctrl);
}
```

### PC attaches to a Provider already running on a phone

1. An Android app provides screen capture or input within its granted device permissions. It starts the Provider with `{"mode":"listen","endpoint":"tcp://127.0.0.1:27183"}` on the phone and shares its connection descriptor with the user's PC over a trusted channel. For example, tapping “Connect to PC” could display a one-time QR code for the PC to scan.
2. For an authorized USB device, the PC runs `adb -s SERIAL forward tcp:0 tcp:27183`. ADB returns the allocated **PC port**. The UI replaces the descriptor's `endpoint` with `tcp://127.0.0.1:<PC port>` and keeps the same `token`.
3. The PC passes this descriptor to `MaaIpcControllerCreate` and calls `PostConnection`. When finished, it removes the forward it created with `adb -s SERIAL forward --remove tcp:<PC port>`. The phone app can then issue a fresh descriptor for another connection.

An existing authenticated, encrypted tunnel can also supply the loopback endpoint. The device UUID is independent of the address and still identifies the device after a port change. The device app handles screen capture and input permissions.

## Provider SDK

C providers reuse `MaaCustomControllerCallbacks`. `MaaControllerProviderCreate` takes the callback table, user context, `MAA_CUSTOM_CONTROLLER_ABI_VERSION` and the caller's table size. It follows the prefix-copy rules of `MaaCustomControllerCreateV2`. The functions and context must remain valid until `Destroy` returns. Required callbacks are `connect`, `connected`, `request_uuid` and `get_features`. Supply other slots for supported operations. The Provider SDK supplies the existing `MaaBuffer` API. Callbacks borrow output buffers for the duration of the call. Backends that hold keys or contacts must release them in `inactive`. [Existing callback table](../../../include/MaaFramework/Instance/MaaCustomController.h)

This entry point serves a Provider launched by a UI. Its caller reads the `connect` descriptor from the environment. A listening phone app passes an output buffer to `Start`, shares the descriptor with the PC, and then calls `Join` on a background thread.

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

- `Start` returns when the endpoint is ready. Device callbacks run when the controller requests an operation. Operations on the same device execute in order. `RequestStop` is safe from a callback. Call `Join` and `Destroy` from outside callbacks. `Join` waits for outstanding callbacks and returns `Succeeded` for orderly closure, `Cancelled` for a local stop, or `Failed` for a connection failure. `Destroy` can request a stop and wait for callbacks. After `Join`, the same Provider may `Start` again with fresh credentials.
- Register optional `bind_target` with `MaaControllerProviderSetBindTargetCallback` before `Start`. The callback receives the existing `BindTargetParam` as JSON and a cancellation query valid for this call. A Win32 Provider finds the window inside its own session. A native ControlUnit adapter can delegate these callbacks to an existing backend. Providers in other languages can also implement the messages below directly. [Target selection parameters](../../../include/MaaControlUnit/BindTargetParam.h)
- The proposed Windows package includes `MaaControllerProvider.exe --backend Win32`. This launcher reads `MAA_CONTROLLER_CONNECTION`, loads the existing `MaaWin32ControlUnit` and initially targets the child session desktop. `BindTarget` selects a window. Projects using this backend only configure the launcher. A phone app can embed the same SDK with platform APIs or the existing Android Native ControlUnit. Each deployment ships the backend it uses. [Win32 factory](../../../include/MaaControlUnit/Win32ControlUnitAPI.h) · [Android Native factory](../../../include/MaaControlUnit/AndroidNativeControlUnitAPI.h)

## Device protocol v1

The peers share a bidirectional ZMQ PAIR connection. Each JSON object occupies one UTF-8 message. Requests contain `_ControlRequest: 1`, a positive `_req_id`, `op` and an `args` object. Responses contain `_ControlResponse: 1`, the corresponding `_resp_id`, `ok`, and two objects, `result` and `error`. On success `error` is empty. On failure `result` is empty and `error` contains a stable `code` and readable `message`. v1 peers ignore unfamiliar extra fields and advertised capabilities. They reply `unsupported` to operations they cannot perform. Wire IDs match messages. The UI keeps using local `MaaCtrlId` values.

| Operation | Result and contract |
| --- | --- |
| `hello` | The dialing peer sends this first. Its `args` contain `protocol: "maa.control-unit"`, integer `version: 1`, `role` (`controller` / `provider`) and the `token`. The listener verifies these and replies with `protocol`, `version` and its own, complementary role. A failed handshake ends the connection. |
| `connect` | The controller issues this after the handshake. Success returns a nonempty device `uuid`, `operations` (an array of supported optional operation names) and `features` (the existing 64-bit `MaaControllerFeature` mask as a decimal string). The standard queries are `connected`, which returns the backend's availability in a boolean `connected` field, and `get_info`, which returns the backend info object or `{}`. |
| `screencap` | The Provider sends a JSON header tagged `_ImageHeader: 1` immediately followed by one message of tightly packed raw pixels, then a successful response referencing the UUID in `result.image`. v1 uses `CV_8UC3` BGR8. The header contains `uuid`, positive `rows` and `cols`, `type: 16` and byte count `size`. Receivers verify `size == rows * cols * 3` and the actual length and reject frames above local limits. |
| Input | `click(x,y)`, `swipe(x1,y1,x2,y2,duration)`, `touch_down` and `touch_move(contact,x,y,pressure)`, `touch_up(contact)`, `click_key`, `key_down` and `key_up(key)`, `input_text(text)`, `scroll(dx,dy)` and `relative_move(dx,dy)`. Grouped operations share the parenthesized `args` fields. Durations are in milliseconds. Screen coordinates are raw pixels from the top left. Key codes and contact IDs follow device conventions. The host uses `features` to select direct or down/up input and honors `NoScalingTouchPoints`. |
| Target and apps | `start_app` and `stop_app(intent)`, `bind_target(target)` and `shell(cmd,timeout)` are optional. `target` is an existing selector object. A successful target change returns current `operations` and `features`. The host clears its cached image and obtains fresh dimensions. `shell` returns a string in `result.output`. Successful input and ordinary app operations return `{}`. |
| `cancel`, `inactive`, `close` | At most one device operation is in flight per connection. `cancel` may be issued while waiting, identifying the request in `args.request_id`. Its reply acknowledges the cancellation request. The original operation reports the final result. `inactive` releases held input and may succeed immediately for a stateless backend. `close` ends this serving session. On disconnection or timeout, the host fails pending work and ends the connection. The Provider releases held input when it detects a disconnection or stops serving. Reconnection starts with a fresh handshake. Inputs already sent are never replayed automatically. |

For example, a Provider can return `{"uuid":"phone-1","operations":["screencap","touch_down","touch_move","touch_up"],"features":"1"}`. The `operations` list must implement any advertised `features`. Missing input capabilities produce `unsupported`. Other standard error codes are `invalid_argument`, `auth_failed`, `version_mismatch`, `failed` and `cancelled`. The local endpoint reports `timeout` or `disconnected` on loss of communication. An input already delivered may have taken effect.

```jsonl
{"_ControlRequest":1,"_req_id":42,"op":"touch_up","args":{"contact":0}}
{"_ControlResponse":1,"_resp_id":42,"ok":true,"result":{},"error":{}}
```

## PI V2 clients

The proposed controller type is `Ipc`. The example is the `controller` section of an `interface.json`. Required field `ipc.launch` takes `Local`, `Win32ChildSession` or `Attach`. The first two require `child_exec` and accept an optional `child_args` array. Executable lookup and working directory follow the PI Agent subprocess rules. The UI creates a listening controller and supplies the descriptor in the child's `MAA_CONTROLLER_CONNECTION` environment variable. For `Attach` the UI obtains an existing Provider's descriptor at runtime. This mode excludes `child_exec` and `child_args`. A Provider can report its PI key-code table in `get_info.keycode_type`, e.g. `Win32` or `Adb`. The UI translates named hotkeys with this table after connecting and disables name conversion if the table is unknown. [PI subprocess and hotkey conventions](../3.3-ProjectInterfaceV2.md)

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

## MaaToolkit · Windows child sessions

`MaaToolkitWin32ChildSession` manages a local interactive child session for the current Windows account. Any desktop program can use it independently of a Provider. The UI may supply an owner window for the Toolkit preview when it creates the handle. The owner must stay valid for the handle's lifetime.

March7thAssistant uses `ConnectToChildSession` on the Windows RDP control and Task Scheduler to start processes in that session by ID. This proposal gives Toolkit ownership of the RDP connection. The Provider calls the device DLL inside the child session. The UI in the main session sends input and receives images over IPC. Input goes to the child desktop while the user continues to use their main desktop. [March7thAssistant RDP control](https://github.com/moesnow/March7thAssistant/blob/4f54dd23624a45b7a735d27a7e5842f9765761a8/app/tools/rdp_control.py#L55-L85) · [Launching in the session](https://github.com/moesnow/March7thAssistant/blob/4f54dd23624a45b7a735d27a7e5842f9765761a8/utils/desktop_twin.py#L263-L280)

| UI action | Toolkit API and behavior |
| --- | --- |
| Show availability | `Create` returns a management handle. `GetInfo` returns `supported`, `enabled`, `state` (`idle`, `opening`, `active` or `disconnected`) and the latest `last_error` (operation ID, code and message). The UI can explain missing Windows support or permissions and a session already in use. `Create` returns `NULL` on other platforms. |
| Enable, open, resume | The UI calls `PostEnable` after the user opts into the persistent system setting. `PostOpen(session, NULL)` creates a new child session with Windows handling sign-in. After success, `GetInfo` provides an opaque `resume_key`. Pass it to reconnect to the same disconnected session. Toolkit verifies the account and logon instance. A session already in use returns `busy`. |
| Launch a program | `PostLaunch` accepts `{"executable":"C:/Maa/bin/MaaControllerProvider.exe","args":["--backend","Win32"],"cwd":"C:/Maa","env":{}}`. The executable and working directory use absolute paths. `args` contains individual arguments. `env` contains UTF-8 string pairs to overlay on the child environment. Operation success means Windows launched the process in the target session. `PostConnection` reports when the Provider is ready. |
| Preview and exit | The preview starts hidden after sign-in. `SetPreviewVisible` toggles it. Hiding it keeps the interactive connection active. `Destroy` releases the preview and disconnects. Explicit `PostLogoff` signs out of the verified session and closes its apps. Input delivery stops if the child session disconnects unexpectedly. |

Each `Post*` returns an operation ID on this handle. `MaaInvalidId` means the operation was rejected. A handle runs one session mutation at a time. The UI can poll `Status` or call `Wait` on a background thread. `RequestCancel` makes a best-effort cancellation request. `Wait` gives the final status. A launch or logoff that already took effect cannot be rolled back. Wait for pending operations before destroying the handle. [Windows Child Sessions](https://learn.microsoft.com/en-us/windows/win32/termserv/child-sessions)

A Windows UI calls `GetInfo`, optionally `PostEnable` with user consent, then `PostOpen`, waiting for each operation to succeed. It can open the target app with `PostLaunch`. It then creates a listening `IpcController`, places the descriptor in the Provider process's `env.MAA_CONTROLLER_CONNECTION` and calls `PostLaunch` for that process in the child session. The main session now calls `MaaControllerPostConnection`, waits for success and calls `MaaTaskerBindController`. A Pipeline can select a window through the existing `BindTarget` action. The Provider resolves the selector inside the child session. The bundled launcher exits when its control connection fails or ends.

The current Win32 backend enumerates processes across the machine when `StopApp` selects by process name. A child-session Provider must scope this operation to its own session or return `unsupported` so that an application with the same name on the main desktop stays open. [Win32 backend](../../../source/MaaWin32ControlUnit/Manager/Win32ControlUnitMgr.cpp)

## Questions for reviewers

1. For UI authors, do `Local`, `Win32ChildSession` and `Attach` cover launching a process and attaching to an external device? Is the descriptor available at the right time for bindings?
2. For Provider authors, does the existing callback table plus optional `BindTarget` suffice? Can each mobile backend map its capabilities, raw coordinates and release of held input on disconnect to these operations?
3. For Windows UI authors, do Toolkit ownership of the preview, explicit logoff and a persistent `resume_key` match how users close and reopen the window?
