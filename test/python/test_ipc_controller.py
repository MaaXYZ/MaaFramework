import json
import multiprocessing
import os
import subprocess
import sys
import tempfile
import time
import unittest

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
        self.peer.send_json({"_ImageHeader": 1, "uuid": "frame", "rows": 2, "cols": 3, "type": 16, "size": 3})
        self.peer.send(bytes(3))
        self.assertTrue(job.wait().failed)

    def test_disconnect_fails_queued_inputs(self):
        self.connect()
        first = self.controller.post_key_down(65)
        second = self.controller.post_key_down(66)
        self.request("key_down", {"key": 65})
        self.peer.close(0)
        self.assertTrue(first.wait().failed)
        self.assertTrue(second.wait().failed)
        self.assertFalse(self.controller.connected)


def close_launcher_before_connect(provider):
    import ctypes
    from multiprocessing.connection import Listener

    session = ctypes.c_ulong()
    if not ctypes.windll.kernel32.ProcessIdToSessionId(os.getpid(), ctypes.byref(session)):
        raise ctypes.WinError()
    address = rf"\\.\pipe\MaaProviderTest-{os.getpid()}"
    with Listener(address, family="AF_PIPE") as listener, subprocess.Popen(
        [provider, "--ready-pipe", address, str(session.value)]
    ) as process:
        try:
            with listener.accept() as connection:
                descriptor = json.loads(connection.recv_bytes(4096))
                if not descriptor.get("token") or not descriptor.get("endpoint"):
                    raise ValueError("Provider published an incomplete descriptor")
            return process.wait(timeout=5)
        finally:
            if process.poll() is None:
                process.kill()


@unittest.skipUnless(sys.platform == "win32", "requires the bundled Windows Provider")
class BundledProviderTest(unittest.TestCase):
    def test_launcher_can_close_without_a_controller(self):
        provider = Library.framework_libpath.with_name("MaaControllerProvider.exe")
        # Bound the entire exchange, including accept() if the Provider fails before publishing.
        with multiprocessing.get_context("spawn").Pool(1) as launcher:
            result = launcher.apply_async(close_launcher_before_connect, (provider,))
            self.assertEqual(result.get(timeout=15), 0)

    def test_connect_and_exit_from_installed_package(self):
        provider = Library.framework_libpath.with_name("MaaControllerProvider.exe")
        with tempfile.TemporaryFile() as diagnostics, subprocess.Popen(
            [provider], stdout=subprocess.PIPE, stderr=diagnostics, text=True, encoding="utf-8"
        ) as process:
            try:
                controller = IpcController(process.stdout.readline())
                self.assertTrue(controller.post_connection().wait().succeeded)
                self.assertTrue(controller.post_screencap().wait().succeeded)
                del controller
                self.assertEqual(process.wait(timeout=10), 0)
                diagnostics.seek(0)
                self.assertNotIn(b"recv canceled", diagnostics.read())
            finally:
                if process.poll() is None:
                    process.kill()

    @unittest.skipUnless(os.getenv("MAA_TEST_WIN32_CHILD_SESSION") == "1", "requires an interactive Windows child desktop")
    def test_click_on_child_desktop(self):
        import ctypes

        # The test window changes color on click and closes itself after the test.
        title = f"MaaChildDesktop-{os.getpid()}"
        app = (
            f"import tkinter as tk; w=tk.Tk(); w.title({title!r}); w.attributes('-fullscreen', True); "
            "w.attributes('-topmost', True); w.configure(bg='#1cbeaf'); "
            "w.bind('<Button-1>', lambda e: w.configure(bg='#bb3377')); "
            "w.after(30000, w.destroy); w.mainloop()"
        )
        with Toolkit.start_win32_child_session_provider() as session:
            controller = IpcController(session.connection)
            try:
                self.assertTrue(controller.post_connection().wait().succeeded)
                self.assertTrue(controller.set_screenshot_use_raw_size(True))
                self.assertTrue(controller.post_start_app(subprocess.list2cmdline([sys.executable, "-c", app])).wait().succeeded)

                def wait_for_color(bgr):
                    deadline = time.monotonic() + 10
                    while time.monotonic() < deadline:
                        image = controller.post_screencap().get(wait=True)
                        height, width = image.shape[:2]
                        x, y = width // 2, height // 2
                        if image[y, x].tolist() == bgr:
                            return x, y
                        time.sleep(0.1)
                    self.fail(f"Child window did not show BGR {bgr}")

                x, y = wait_for_color([0xaf, 0xbe, 0x1c])
                self.assertFalse(ctypes.windll.user32.FindWindowW(None, title), "Test window appeared on the main desktop")
                self.assertTrue(controller.post_click(x, y).wait().succeeded)
                wait_for_color([0x77, 0x33, 0xbb])
            finally:
                del controller


if __name__ == "__main__":
    unittest.main()
