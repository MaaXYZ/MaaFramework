import json
import multiprocessing
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from contextlib import contextmanager
from pathlib import Path

import numpy
import zmq

from maa.controller import IpcController
from maa.library import Library
from maa.resource import Resource
from maa.tasker import Tasker
from maa.toolkit import Toolkit


class IpcControllerTest(unittest.TestCase):
    def setUp(self):
        self.peer = zmq.Context.instance().socket(zmq.PAIR)
        self.peer.rcvtimeo = self.peer.sndtimeo = 5000
        self.addCleanup(self.peer.close, 0)
        self.peer.bind("tcp://127.0.0.1:*")
        endpoint = self.peer.get_string(zmq.LAST_ENDPOINT)
        self.controller = IpcController(json.dumps({"endpoint": endpoint, "token": "test-token"}))

    def request(self, op, args):
        request = self.peer.recv_json()
        self.assertEqual(request["_ControlRequest"], 1)
        self.assertEqual(request["op"], op)
        self.assertEqual(request["args"], args)
        return request["_req_id"]

    def reply(self, request_id, ok, result):
        self.peer.send_json({"_ControlResponse": 1, "_resp_id": request_id, "ok": ok, "result": result})

    def connect(self, ok=True):
        job = self.controller.post_connection()
        request_id = self.request("connect", {"version": 1, "token": "test-token"})
        self.reply(request_id, ok, {"uuid": "test-device", "features": "0"} if ok else {})
        self.assertEqual(job.wait().succeeded, ok)

    def test_screenshot_and_input(self):
        self.connect()
        self.assertEqual(self.controller.uuid, "test-device")
        resource, tasker = Resource(), Tasker()
        self.assertTrue(tasker.bind(resource, self.controller))
        self.controller.set_screenshot_use_raw_size(True)
        job = self.controller.post_screencap()
        request_id = self.request("screencap", {})
        pixels = numpy.arange(18, dtype=numpy.uint8).reshape(2, 3, 3)
        self.peer.send_json({"_ImageHeader": 1, "uuid": "frame", "rows": 2, "cols": 3, "type": 16, "size": pixels.nbytes})
        self.peer.send(pixels.tobytes())
        self.reply(request_id, True, {"image": "frame"})
        numpy.testing.assert_array_equal(job.get(wait=True), pixels)

        job = self.controller.post_click(2, 1)
        self.reply(self.request("click", {"x": 2, "y": 1}), True, {})
        self.assertTrue(job.wait().succeeded)
        job = self.controller.post_start_app("test-app")
        self.reply(self.request("start_app", {"intent": "test-app"}), False, {})
        self.assertTrue(job.wait().failed)

    def test_failed_handshake(self):
        self.connect(ok=False)
        self.assertFalse(self.controller.connected)

    def test_mismatched_response_id(self):
        job = self.controller.post_connection()
        request_id = self.request("connect", {"version": 1, "token": "test-token"})
        self.reply(request_id + 1, True, {"uuid": "other-device", "features": "0"})
        self.assertTrue(job.wait().failed)

    def test_truncated_image(self):
        self.connect()
        job = self.controller.post_screencap()
        self.request("screencap", {})
        self.peer.send_json({"_ImageHeader": 1, "uuid": "frame", "rows": 2, "cols": 3, "type": 16, "size": 18})
        self.peer.send(bytes(3))
        self.assertTrue(job.wait().failed)

    def test_inconsistent_image_header_fails_before_reading_pixels(self):
        self.connect()
        job = self.controller.post_screencap()
        self.request("screencap", {})
        self.peer.send_json({"_ImageHeader": 1, "uuid": "frame", "rows": 2, "cols": 3, "type": 16, "size": 3})

        # Leave the peer open without sending pixels. Waiting for the frame would take the 30 s transport timeout.
        deadline = time.monotonic() + 5
        while not job.done and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertTrue(job.failed)
        self.assertFalse(self.controller.connected)

    def test_disconnect_fails_queued_inputs(self):
        self.connect()
        first = self.controller.post_key_down(65)
        second = self.controller.post_key_down(66)
        self.request("key_down", {"key": 65})
        self.peer.close(0)
        self.assertTrue(first.wait().failed)
        self.assertTrue(second.wait().failed)
        self.assertFalse(self.controller.connected)


@contextmanager
def managed_process(args, **kwargs):
    with subprocess.Popen(args, **kwargs) as process:
        try:
            yield process
        finally:
            if process.poll() is None:
                process.kill()


def close_launcher_before_connect(provider):
    import ctypes
    from multiprocessing.connection import Listener

    session = ctypes.c_ulong()
    if not ctypes.windll.kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(session)):
        raise ctypes.WinError()
    address = rf"\\.\pipe\MaaProviderTest-{os.getpid()}"
    # Match Task Scheduler's fresh console so redirected CI output cannot mask stale console handles.
    startup = subprocess.STARTUPINFO()
    startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    with Listener(address, family="AF_PIPE") as listener, managed_process(
        [provider, "--ready-pipe", address, str(session.value)], creationflags=subprocess.CREATE_NEW_CONSOLE, startupinfo=startup
    ) as process:
        with listener.accept() as connection:
            # AF_PIPE reads one Windows pipe message per WriteFile, including this raw JSON descriptor.
            descriptor = json.loads(connection.recv_bytes(4096))
            if not descriptor.get("token") or not descriptor.get("endpoint"):
                raise ValueError("Provider published an incomplete descriptor")
        return process.wait(timeout=5)


@unittest.skipUnless(sys.platform == "win32", "requires the bundled Windows Provider")
class BundledProviderTest(unittest.TestCase):
    def test_reserved_child_session_rejects_startup(self):
        import ctypes
        from ctypes import wintypes

        for name in ("MaaChildSessionHost.exe", "MaaControllerProvider.exe"):
            executable = Library.toolkit_libpath.with_name(name)
            self.assertTrue(executable.is_file(), f"Missing child-session executable: {executable}")

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel.CreateMutexW.argtypes = [wintypes.LPVOID, wintypes.BOOL, wintypes.LPCWSTR]
        kernel.CreateMutexW.restype = wintypes.HANDLE
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        reservation = kernel.CreateMutexW(None, False, r"Global\MaaFramework.Win32ChildSession")
        self.assertTrue(reservation)
        self.addCleanup(kernel.CloseHandle, reservation)
        with self.assertRaises(RuntimeError):
            Toolkit.start_win32_child_session_provider()

    def test_launcher_can_close_without_a_controller(self):
        provider = Library.framework_libpath.with_name("MaaControllerProvider.exe")
        # Bound the entire exchange, including accept() if the Provider fails before publishing.
        with multiprocessing.get_context("spawn").Pool(1) as launcher:
            result = launcher.apply_async(close_launcher_before_connect, (provider,))
            self.assertEqual(result.get(timeout=15), 0)

    @contextmanager
    def standalone_provider(self):
        provider = Library.framework_libpath.with_name("MaaControllerProvider.exe")
        with tempfile.TemporaryFile() as diagnostics, managed_process(
            [provider], stdout=subprocess.PIPE, stderr=diagnostics, text=True, encoding="utf-8"
        ) as process:
            yield process.stdout.readline()
            self.assertEqual(process.wait(timeout=10), 0)
            diagnostics.seek(0)
            self.assertNotIn(b"recv canceled", diagnostics.read())

    def test_rejected_handshake_preserves_connection_string(self):
        with self.standalone_provider() as connection:
            descriptor = json.loads(connection)
            descriptor["token"] += "-stale"
            rejected = IpcController(json.dumps(descriptor))
            self.assertTrue(rejected.post_connection().wait().failed)
            controller = IpcController(connection)
            try:
                self.assertTrue(controller.post_connection().wait().succeeded)
                self.assertTrue(controller.post_screencap().wait().succeeded)
            finally:
                del controller

    def test_connect_and_exit_from_installed_package(self):
        with self.standalone_provider() as connection:
            controller = IpcController(connection)
            try:
                self.assertTrue(controller.post_connection().wait().succeeded)
                self.assertTrue(controller.post_screencap().wait().succeeded)
                with tempfile.TemporaryDirectory() as directory:
                    fixture = Path(directory, f"MaaStopApp-{os.getpid()}.exe")
                    shutil.copyfile(Path(os.environ["SystemRoot"], "System32", "ping.exe"), fixture)
                    with managed_process(
                        [str(fixture), "-n", "60", "127.0.0.1"], stdout=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW
                    ) as process:
                        self.assertTrue(controller.post_stop_app(fixture.name).wait().succeeded)
                        self.assertEqual(process.wait(timeout=5), 0)
            finally:
                del controller

    @unittest.skipUnless(os.getenv("MAA_TEST_WIN32_PROVIDER_DESKTOP") == "1", "uses the interactive Windows desktop")
    def test_input_on_provider_desktop(self):
        self.exercise_desktop(self.standalone_provider, child=False)

    @unittest.skipUnless(os.getenv("MAA_TEST_WIN32_CHILD_RESUME") == "1", "creates and logs off a disposable desktop")
    def test_disconnect_resume_and_logoff(self):
        import ctypes
        from ctypes import wintypes

        class WTSINFOW(ctypes.Structure):
            _fields_ = [
                ("State", ctypes.c_int),
                ("SessionId", wintypes.DWORD),
                ("TrafficCounters", wintypes.DWORD * 6),
                ("WinStationName", ctypes.c_wchar * 32),
                ("Domain", ctypes.c_wchar * 17),
                ("UserName", ctypes.c_wchar * 21),
                ("ConnectTime", ctypes.c_longlong),
                ("DisconnectTime", ctypes.c_longlong),
                ("LastInputTime", ctypes.c_longlong),
                ("LogonTime", ctypes.c_longlong),
                ("CurrentTime", ctypes.c_longlong),
            ]

        wts = ctypes.WinDLL("wtsapi32", use_last_error=True)

        def child_id():
            child = wintypes.DWORD()
            if not wts.WTSGetChildSessionId(ctypes.byref(child)):
                self.assertEqual(ctypes.get_last_error(), 1168)  # ERROR_NOT_FOUND
                return None
            return None if child.value == 0xFFFFFFFF else child.value

        def session_info(sid):
            buffer = wintypes.LPVOID()
            size = wintypes.DWORD()
            if not wts.WTSQuerySessionInformationW(None, sid, 24, ctypes.byref(buffer), ctypes.byref(size)):  # WTSSessionInfo
                self.assertIn(ctypes.get_last_error(), (2, 7022))
                return None
            try:
                self.assertGreaterEqual(size.value, ctypes.sizeof(WTSINFOW))
                return WTSINFOW.from_buffer_copy(ctypes.string_at(buffer, ctypes.sizeof(WTSINFOW)))
            finally:
                wts.WTSFreeMemory(buffer)

        self.assertIsNone(child_id(), "refusing to take over an existing desktop")
        identity = None

        def verify_child():
            nonlocal identity
            sid = child_id()
            self.assertTrue(sid)
            info = session_info(sid)
            self.assertIsNotNone(info)
            self.assertEqual(info.SessionId, sid)
            self.assertGreater(info.LogonTime, 0)
            if identity is None:
                identity = (sid, info.LogonTime)
            else:
                self.assertEqual((sid, info.LogonTime), identity)
            return info.State

        @contextmanager
        def child_provider():
            with Toolkit.start_win32_child_session_provider() as session:
                verify_child()
                yield session.connection
            self.assertEqual(verify_child(), 4)  # WTSDisconnected

        try:
            self.exercise_desktop(child_provider, child=True)
        finally:
            if identity is not None:
                self.assertEqual(verify_child(), 4)  # WTSDisconnected
                self.assertTrue(Toolkit.logoff_win32_child_session())

        # WTS can retain the old child ID briefly after logoff.
        sid, _ = identity
        self.assertIn(child_id(), (None, sid))
        self.assertIsNone(session_info(sid), "Resumed desktop still exists after Logoff")
        self.assertTrue(Toolkit.logoff_win32_child_session())

    def exercise_desktop(self, provider, child):
        import ctypes
        from ctypes import wintypes
        from textwrap import dedent

        def parent_cursor():
            point = wintypes.POINT()
            self.assertTrue(ctypes.windll.user32.GetPhysicalCursorPos(ctypes.byref(point)))
            return point.x, point.y

        def wait_for_color(controller, bgr):
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                image = controller.post_screencap().get(wait=True)
                if image is None:
                    time.sleep(0.1)
                    continue
                height, width = image.shape[:2]
                x, y = width // 2, height // 2
                if image[y, x].tolist() == bgr:
                    return x, y
                time.sleep(0.1)
            self.fail(f"Test window did not show BGR {bgr}")

        title = f"MaaChildDesktop-{os.getpid()}"
        # Keep the window alive through an interactive sign-in, and close it even if the test fails.
        lifetime = tempfile.NamedTemporaryFile()
        self.addCleanup(lifetime.close)
        clicked_rgb = b"\xbb" + os.urandom(2)
        clicked_bgr = list(reversed(clicked_rgb))
        keyed_rgb = b"\x77" + clicked_rgb[1:]
        keyed_bgr = list(reversed(keyed_rgb))
        typed_rgb = b"\x55" + clicked_rgb[1:]
        typed_bgr = list(reversed(typed_rgb))
        sample_text = "Maa42中文"
        app = dedent(f"""\
            import os
            import tkinter as tk

            w = tk.Tk()
            w.title({title!r})
            w.attributes('-fullscreen', True)
            w.attributes('-topmost', True)
            text = tk.StringVar()
            entry = tk.Entry(w, textvariable=text, bg='#1cbeaf')
            entry.pack(fill='both', expand=True)

            def click(event):
                entry.focus_force()
                entry.configure(bg='#{clicked_rgb.hex()}')

            def press_space(event):
                entry.configure(bg='#{keyed_rgb.hex()}')
                return 'break'

            def text_changed(*_):
                if text.get() == {sample_text!r}:
                    entry.configure(bg='#{typed_rgb.hex()}')

            def check_lifetime():
                if os.path.exists({lifetime.name!r}):
                    w.after(500, check_lifetime)
                else:
                    w.destroy()

            entry.bind('<Button-1>', click)
            entry.bind('<space>', press_space)
            text.trace_add('write', text_changed)
            check_lifetime()
            w.mainloop()
        """)
        pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
        launch = subprocess.list2cmdline([pythonw if os.path.isfile(pythonw) else sys.executable, "-c", app])
        with provider() as connection:
            controller = IpcController(connection)
            try:
                self.assertTrue(controller.post_connection().wait().succeeded)
                self.assertTrue(controller.set_screenshot_use_raw_size(True))
                self.assertTrue(controller.post_start_app(launch).wait().succeeded)

                x, y = wait_for_color(controller, [0xaf, 0xbe, 0x1c])
                if child:
                    self.assertFalse(ctypes.windll.user32.FindWindowW(None, title), "Test window appeared on the main desktop")
                if child and parent_cursor() == (x, y):
                    x //= 2
                self.assertTrue(controller.post_click(x, y).wait().succeeded)
                wait_for_color(controller, clicked_bgr)
                if child:
                    self.assertNotEqual(parent_cursor(), (x, y), "Child click moved the main desktop cursor")
                self.assertTrue(controller.post_click_key(0x20).wait().succeeded)  # VK_SPACE
                wait_for_color(controller, keyed_bgr)
                self.assertTrue(controller.post_input_text(sample_text).wait().succeeded)
                wait_for_color(controller, typed_bgr)
            finally:
                del controller

        if not child:
            return
        # Reconnecting to the child session should reveal the same application's last input.
        with provider() as connection:
            controller = IpcController(connection)
            try:
                self.assertTrue(controller.post_connection().wait().succeeded)
                self.assertTrue(controller.set_screenshot_use_raw_size(True))
                wait_for_color(controller, typed_bgr)
            finally:
                del controller


if __name__ == "__main__":
    unittest.main()
