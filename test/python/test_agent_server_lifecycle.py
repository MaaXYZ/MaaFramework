"""Regression tests for AgentServer lifecycle, teardown, and Issue #1708."""

from pathlib import Path
import queue
import socket
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
from typing import Optional
import unittest
import uuid

import zmq

from maa.agent_client import AgentClient
from maa.library import Library
from maa.resource import Resource


def reserve_unused_tcp_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


class BoundedLineReader:
    """Read lines from a subprocess stream with a bounded timeout across platforms."""

    def __init__(self, stream):
        self._queue: queue.Queue[Optional[str]] = queue.Queue()
        self._thread = threading.Thread(target=self._pump, args=(stream,), daemon=True)
        self._thread.start()

    def _pump(self, stream) -> None:
        try:
            for line in stream:
                self._queue.put(line)
        finally:
            self._queue.put(None)

    def readline(self, timeout: float = 10.0) -> str:
        try:
            line = self._queue.get(timeout=timeout)
        except queue.Empty as exc:
            raise TimeoutError(f"Timed out waiting for subprocess output after {timeout}s") from exc
        return "" if line is None else line

    def wait_for_line(self, expected: str, timeout: float = 10.0) -> list[str]:
        deadline = time.monotonic() + timeout
        seen: list[str] = []
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"Timed out waiting for {expected!r}; saw: {seen!r}")
            line = self.readline(timeout=remaining)
            if not line:
                raise AssertionError(f"Subprocess closed stdout before {expected!r}; saw: {seen!r}")
            stripped = line.strip()
            seen.append(stripped)
            if stripped == expected:
                return seen


class AgentServerLifecycleTest(unittest.TestCase):
    def run_agent_script(self, script: str, *args: str, timeout: float = 15.0) -> subprocess.CompletedProcess:
        return subprocess.run(
            [sys.executable, "-c", textwrap.dedent(script), *args],
            capture_output=True,
            text=True,
            timeout=timeout,
        )

    def assert_clean_exit(self, result: subprocess.CompletedProcess) -> None:
        combined = result.stdout + result.stderr
        self.assertEqual(result.returncode, 0, combined)
        self.assertNotIn("Assertion failed", combined)

    def test_register_only_exits_cleanly(self):
        result = self.run_agent_script(
            """
            from maa.agent.agent_server import AgentServer
            from maa.context import ContextEventSink
            from maa.controller import ControllerEventSink
            from maa.custom_action import CustomAction
            from maa.custom_recognition import CustomRecognition
            from maa.resource import ResourceEventSink
            from maa.tasker import TaskerEventSink

            @AgentServer.custom_action("probe_action")
            class ProbeAction(CustomAction):
                def run(self, context, argv):
                    return True

            @AgentServer.custom_recognition("probe_reco")
            class ProbeReco(CustomRecognition):
                def analyze(self, context, argv):
                    return CustomRecognition.AnalyzeResult(box=(0, 0, 1, 1), detail="")

            @AgentServer.resource_sink()
            class ProbeResSink(ResourceEventSink):
                pass

            @AgentServer.controller_sink()
            class ProbeCtrlSink(ControllerEventSink):
                pass

            @AgentServer.tasker_sink()
            class ProbeTaskerSink(TaskerEventSink):
                pass

            @AgentServer.context_sink()
            class ProbeCtxSink(ContextEventSink):
                pass

            print("registered")
            """
        )
        self.assert_clean_exit(result)
        self.assertIn("registered", result.stdout)

    @unittest.skipUnless(sys.platform == "win32", "Windows-specific Winsock teardown regression")
    def test_register_only_does_not_create_zmq_context(self):
        # Resetting Winsock invalidates any open sockets in the process. Before lazy
        # zmq::context_t initialization, registering a custom action eagerly created a
        # ZeroMQ context whose signaler sockets then hit signaler.cpp:120 / ip.cpp:305.
        for call_shutdown in ("0", "1"):
            with self.subTest(call_shutdown=call_shutdown):
                result = self.run_agent_script(
                    """
                    import ctypes
                    import sys
                    from maa.agent.agent_server import AgentServer
                    from maa.custom_action import CustomAction

                    @AgentServer.custom_action("probe")
                    class Probe(CustomAction):
                        def run(self, context, argv):
                            return True

                    ws2 = ctypes.WinDLL("ws2_32")
                    while ws2.WSACleanup() == 0:
                        pass
                    buf = ctypes.create_string_buffer(512)
                    assert ws2.WSAStartup(0x0202, buf) == 0

                    if sys.argv[1] == "1":
                        AgentServer.shut_down()

                    print("ok")
                    """,
                    call_shutdown,
                )
                self.assert_clean_exit(result)
                self.assertIn("ok", result.stdout)

    def test_start_up_without_shut_down_exits_cleanly(self):
        for detach in ("0", "1"):
            with self.subTest(detach=detach):
                port = reserve_unused_tcp_port()
                result = self.run_agent_script(
                    """
                    import sys
                    import time
                    from maa.agent.agent_server import AgentServer

                    assert AgentServer.start_up(sys.argv[1])
                    if sys.argv[2] == "1":
                        AgentServer.detach()
                    # Ensure msg_thread enters AgentServer::poll() before process exit.
                    time.sleep(0.2)
                    print("exiting")
                    """,
                    str(port),
                    detach,
                )
                self.assert_clean_exit(result)
                self.assertIn("exiting", result.stdout)

    def test_shut_down_stops_idle_and_detached_loop_and_allows_restart(self):
        port1 = reserve_unused_tcp_port()
        port2 = reserve_unused_tcp_port()
        port3 = reserve_unused_tcp_port()
        result = self.run_agent_script(
            """
            import sys
            import time
            from maa.agent.agent_server import AgentServer

            # Calling shut_down before start_up is a safe no-op.
            AgentServer.shut_down()

            # 1) Active joinable loop waiting in poll() must stop promptly on shut_down().
            assert AgentServer.start_up(sys.argv[1])
            assert not AgentServer.start_up(sys.argv[1])
            time.sleep(0.25)
            AgentServer.shut_down()

            # 2) Detached loop must synchronize cleanly with shut_down().
            assert AgentServer.start_up(sys.argv[2])
            AgentServer.detach()
            time.sleep(0.25)
            AgentServer.shut_down()

            # 3) Server can be started again after shut_down().
            assert AgentServer.start_up(sys.argv[3])
            time.sleep(0.1)
            AgentServer.shut_down()
            print("restarted")
            """,
            str(port1),
            str(port2),
            str(port3),
        )
        self.assert_clean_exit(result)
        self.assertIn("restarted", result.stdout)

    def test_shut_down_does_not_hang_when_peer_gone(self):
        ctx = zmq.Context()
        peer = ctx.socket(zmq.PAIR)
        peer.bind("tcp://127.0.0.1:*")
        endpoint = peer.get_string(zmq.LAST_ENDPOINT)
        port = endpoint.rsplit(":", 1)[1]

        script = textwrap.dedent(
            """
            import sys
            from maa.agent.agent_server import AgentServer
            from maa.define import MaaEventCallback
            from maa.library import Library

            AgentServer._set_api_properties()

            @MaaEventCallback
            def on_context_event(handle, msg, details, trans_arg):
                print("in_callback", flush=True)
                sys.stdin.readline()
                # Defer shutdown until handle_context_event finishes queueing its reply
                # onto the already-closed peer socket (no wire ShutdownRequest race).
                AgentServer.shut_down()

            assert Library.agent_server().MaaAgentServerAddContextSink(on_context_event, None) != 0
            assert AgentServer.start_up(sys.argv[1])
            print("started", flush=True)
            AgentServer.join()
            AgentServer.shut_down()
            print("done", flush=True)
            """
        )
        with subprocess.Popen(
            [sys.executable, "-c", script, port],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        ) as proc:
            try:
                assert proc.stdout is not None and proc.stdin is not None
                reader = BoundedLineReader(proc.stdout)
                reader.wait_for_line("started")

                # Block the server inside a context event callback, then close the peer
                # BEFORE the callback returns so ContextEventResponse remains undelivered.
                peer.send_json(
                    {
                        "_ContextEventRequest": 1,
                        "context_id": "ctx",
                        "message": "hang_probe",
                        "details": {},
                    }
                )
                reader.wait_for_line("in_callback")

                peer.close(linger=0)
                ctx.term()
                peer = None
                ctx = None

                proc.stdin.write("go\n")
                proc.stdin.flush()
                reader.wait_for_line("done", timeout=10.0)
                returncode = proc.wait(timeout=10.0)
                stderr = proc.stderr.read() if proc.stderr is not None else ""
                self.assertEqual(returncode, 0, stderr)
                self.assertNotIn("Assertion failed", stderr)
            finally:
                if peer is not None:
                    peer.close(linger=0)
                if ctx is not None:
                    ctx.term()
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)

    def test_shut_down_from_callback_delivers_reply_and_allows_restart(self):
        ctx = zmq.Context()
        peer = ctx.socket(zmq.PAIR)
        peer.rcvtimeo = 5000
        peer.bind("tcp://127.0.0.1:*")
        port1 = peer.get_string(zmq.LAST_ENDPOINT).rsplit(":", 1)[1]
        port2 = str(reserve_unused_tcp_port())

        script = textwrap.dedent(
            """
            import sys
            from maa.agent.agent_server import AgentServer
            from maa.define import MaaEventCallback
            from maa.library import Library

            AgentServer._set_api_properties()

            @MaaEventCallback
            def on_context_event(handle, msg, details, trans_arg):
                AgentServer.shut_down()

            assert Library.agent_server().MaaAgentServerAddContextSink(on_context_event, None) != 0
            assert AgentServer.start_up(sys.argv[1])
            print("started", flush=True)
            AgentServer.join()
            # Server must be reusable directly after deferred callback shutdown.
            assert AgentServer.start_up(sys.argv[2])
            AgentServer.shut_down()
            print("restarted", flush=True)
            """
        )
        with subprocess.Popen(
            [sys.executable, "-c", script, port1, port2],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        ) as proc:
            try:
                assert proc.stdout is not None
                reader = BoundedLineReader(proc.stdout)
                reader.wait_for_line("started")
                peer.send_json(
                    {
                        "_ContextEventRequest": 1,
                        "context_id": "ctx",
                        "message": "cb_shutdown",
                        "details": {},
                    }
                )
                reply = peer.recv_json()
                self.assertEqual(reply.get("_ContextEventResponse"), 1)
                reader.wait_for_line("restarted", timeout=10.0)
                returncode = proc.wait(timeout=10.0)
                stderr = proc.stderr.read() if proc.stderr is not None else ""
                self.assertEqual(returncode, 0, stderr)
                self.assertNotIn("Assertion failed", stderr)
            finally:
                peer.close(linger=0)
                ctx.term()
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)

    def test_start_up_from_callback_during_shut_down_does_not_deadlock(self):
        ctx = zmq.Context()
        peer = ctx.socket(zmq.PAIR)
        peer.bind("tcp://127.0.0.1:*")
        port1 = peer.get_string(zmq.LAST_ENDPOINT).rsplit(":", 1)[1]
        port2 = str(reserve_unused_tcp_port())

        script = textwrap.dedent(
            """
            import sys
            import threading
            import time
            from maa.agent.agent_server import AgentServer
            from maa.define import MaaEventCallback
            from maa.library import Library

            AgentServer._set_api_properties()
            entered = threading.Event()
            callback_result = []

            @MaaEventCallback
            def on_context_event(handle, msg, details, trans_arg):
                entered.set()
                # Let the main thread enter shut_down() and hold lifecycle_mutex_.
                time.sleep(0.15)
                callback_result.append(AgentServer.start_up(sys.argv[2]))

            assert Library.agent_server().MaaAgentServerAddContextSink(on_context_event, None) != 0
            assert AgentServer.start_up(sys.argv[1])
            print("started", flush=True)
            assert entered.wait(timeout=10.0)
            AgentServer.shut_down()
            assert callback_result == [False], callback_result
            print("no_deadlock", flush=True)
            """
        )
        with subprocess.Popen(
            [sys.executable, "-c", script, port1, port2],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        ) as proc:
            try:
                assert proc.stdout is not None
                reader = BoundedLineReader(proc.stdout)
                reader.wait_for_line("started")
                peer.send_json(
                    {
                        "_ContextEventRequest": 1,
                        "context_id": "ctx",
                        "message": "reentrant_start",
                        "details": {},
                    }
                )
                reader.wait_for_line("no_deadlock", timeout=10.0)
                returncode = proc.wait(timeout=10.0)
                stderr = proc.stderr.read() if proc.stderr is not None else ""
                self.assertEqual(returncode, 0, stderr)
                self.assertNotIn("Assertion failed", stderr)
            finally:
                peer.close(linger=0)
                ctx.term()
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)

    def test_ipc_socket_file_not_removed_by_agent_server(self):
        # Keep the identifier short so the Unix domain socket path stays within macOS's 104-byte sun_path limit.
        ident = f"p-{uuid.uuid4().hex[:8]}"
        client = AgentClient(ident)
        if client.identifier.isdigit():
            self.skipTest("System fell back to TCP mode for Agent IPC")

        temp_dir = Path("C:/Temp") if sys.platform == "win32" else Path(tempfile.gettempdir())
        sock_path = temp_dir / f"maafw-agent-{client.identifier}.sock"
        if not sock_path.exists():
            self.skipTest(f"IPC socket file not present at expected path: {sock_path}")

        result = self.run_agent_script(
            """
            import sys
            import time
            from maa.agent.agent_server import AgentServer

            assert AgentServer.start_up(sys.argv[1])
            time.sleep(0.1)
            AgentServer.shut_down()
            """,
            client.identifier,
        )
        self.assert_clean_exit(result)
        self.assertTrue(sock_path.exists(), f"AgentServer removed bound IPC socket file: {sock_path}")
        del client

    def test_connect_and_disconnect_round_trip(self):
        resource = Resource()
        client = AgentClient.create_tcp(0)
        self.assertTrue(client.bind(resource))
        self.assertTrue(client.set_timeout(5000))

        script = textwrap.dedent(
            """
            import sys
            from maa.agent.agent_server import AgentServer
            from maa.custom_action import CustomAction

            @AgentServer.custom_action("round_trip_action")
            class RoundTripAction(CustomAction):
                def run(self, context, argv):
                    return True

            assert AgentServer.start_up(sys.argv[1])
            print("started", flush=True)
            AgentServer.join()
            AgentServer.shut_down()
            print("stopped", flush=True)
            """
        )
        with subprocess.Popen(
            [sys.executable, "-c", script, client.identifier],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        ) as proc:
            try:
                assert proc.stdout is not None
                reader = BoundedLineReader(proc.stdout)
                reader.wait_for_line("started")
                self.assertTrue(client.connect())
                self.assertIn("round_trip_action", resource.custom_action_list)
                self.assertTrue(client.disconnect())
                reader.wait_for_line("stopped", timeout=10.0)
                returncode = proc.wait(timeout=10.0)
                stderr = proc.stderr.read() if proc.stderr is not None else ""
                self.assertEqual(returncode, 0, stderr)
                self.assertNotIn("Assertion failed", stderr)
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=5)

    @unittest.skipUnless(sys.platform == "win32", "Windows FreeLibrary unload check")
    def test_windows_free_library_after_register_and_shutdown(self):
        dll_path = Path(Library.agent_server_libpath or (Path(Library.framework_libpath).parent / "MaaAgentServer.dll"))
        if not dll_path.is_file():
            self.skipTest(f"MaaAgentServer.dll not found: {dll_path}")

        for mode in ("normal", "detached", "active_unclosed"):
            with self.subTest(mode=mode):
                port = reserve_unused_tcp_port()
                result = self.run_agent_script(
                    """
                    import ctypes
                    import sys
                    import time
                    from maa.define import MaaBool, MaaCustomActionCallback

                    dll = ctypes.WinDLL(sys.argv[1])
                    dll.MaaAgentServerRegisterCustomAction.argtypes = [
                        ctypes.c_char_p,
                        MaaCustomActionCallback,
                        ctypes.c_void_p,
                    ]
                    dll.MaaAgentServerRegisterCustomAction.restype = MaaBool
                    dll.MaaAgentServerStartUp.argtypes = [ctypes.c_char_p]
                    dll.MaaAgentServerStartUp.restype = MaaBool
                    dll.MaaAgentServerDetach.argtypes = []
                    dll.MaaAgentServerDetach.restype = None
                    dll.MaaAgentServerShutDown.argtypes = []
                    dll.MaaAgentServerShutDown.restype = None

                    @MaaCustomActionCallback
                    def cb(*args):
                        return 1

                    mode = sys.argv[3]
                    assert dll.MaaAgentServerRegisterCustomAction(b"probe", cb, None)
                    assert dll.MaaAgentServerStartUp(sys.argv[2].encode())
                    if mode == "detached":
                        dll.MaaAgentServerDetach()
                    time.sleep(0.15)
                    if mode != "active_unclosed":
                        dll.MaaAgentServerShutDown()

                    handle = dll._handle
                    del dll
                    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
                    kernel32.FreeLibrary.argtypes = [ctypes.c_void_p]
                    kernel32.FreeLibrary.restype = ctypes.c_int
                    kernel32.GetModuleHandleW.argtypes = [ctypes.c_wchar_p]
                    kernel32.GetModuleHandleW.restype = ctypes.c_void_p
                    assert kernel32.FreeLibrary(handle) != 0

                    still_loaded = kernel32.GetModuleHandleW("MaaAgentServer.dll") is not None
                    if mode == "active_unclosed":
                        # Module remains pinned while background threads are still active.
                        assert still_loaded
                    else:
                        assert not still_loaded
                    print("ok", mode)
                    """,
                    str(dll_path),
                    str(port),
                    mode,
                )
                self.assert_clean_exit(result)
                self.assertIn(f"ok {mode}", result.stdout)


if __name__ == "__main__":
    unittest.main()
