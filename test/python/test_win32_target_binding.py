"""Exercise cold startup and window replacement against the real Win32 backend."""

import ctypes
from ctypes import wintypes as w
import itertools
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time
import unittest


VK_F23 = 0x86
VK_F24 = 0x87


WM_SNAPSHOT = 0x8001  # WM_APP + 1
snapshot_ids = itertools.count(1)


def create_window_fixture(directory, wnd_proc=None):
    class WindowClass(ctypes.Structure):
        _fields_ = [
            ("style", w.UINT), ("wnd_proc", ctypes.c_void_p), ("class_extra", ctypes.c_int),
            ("window_extra", ctypes.c_int), ("instance", w.HINSTANCE), ("icon", w.HICON),
            ("cursor", w.HANDLE), ("background", w.HBRUSH), ("menu", w.LPCWSTR), ("name", w.LPCWSTR),
        ]

    class Message(ctypes.Structure):
        _fields_ = w.MSG._fields_ + [("lPrivate", w.DWORD)]

    user32 = ctypes.windll.user32
    kernel32 = ctypes.windll.kernel32
    kernel32.GetModuleHandleW.argtypes = [w.LPCWSTR]
    kernel32.GetModuleHandleW.restype = w.HMODULE
    instance = kernel32.GetModuleHandleW(None)
    cls = WindowClass()
    user32.DefWindowProcW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
    user32.DefWindowProcW.restype = ctypes.c_ssize_t
    cls.wnd_proc = ctypes.cast(wnd_proc or user32.DefWindowProcW, ctypes.c_void_p)
    cls.instance = instance
    cls.name = "MaaBindTargetFixture"
    user32.RegisterClassW.argtypes = [ctypes.POINTER(WindowClass)]
    if not user32.RegisterClassW(ctypes.byref(cls)):
        raise ctypes.WinError()

    user32.CreateWindowExW.argtypes = [
        w.DWORD, w.LPCWSTR, w.LPCWSTR, w.DWORD, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
        w.HWND, w.HMENU, w.HINSTANCE, w.LPVOID,
    ]
    user32.CreateWindowExW.restype = w.HWND
    user32.DestroyWindow.argtypes = [w.HWND]
    user32.PeekMessageW.argtypes = [ctypes.POINTER(Message), w.HWND, w.UINT, w.UINT, w.UINT]
    user32.DispatchMessageW.argtypes = [ctypes.POINTER(Message)]
    user32.DispatchMessageW.restype = ctypes.c_ssize_t

    def open_window(role, width):
        # WS_EX_NOACTIVATE, WS_POPUP | WS_VISIBLE
        hwnd = user32.CreateWindowExW(
            0x08000000, cls.name, f"{directory.name}-{role}", 0x90000000, 20, 20, width, 120,
            None, None, instance, None,
        )
        if not hwnd:
            raise ctypes.WinError()
        return hwnd

    return user32, Message, open_window


def run_window_fixture(directory):
    user32, Message, open_window = create_window_fixture(directory)
    game = open_window("Game", 160)
    launcher = open_window("Launcher", 240)
    windows = {game: "Game", launcher: "Launcher"}
    (directory / "handles.tmp").write_text(json.dumps({"Game": game, "Launcher": launcher}))
    (directory / "handles.tmp").rename(directory / "handles.json")
    events = []
    msg = Message()
    deadline = time.monotonic() + 90
    while directory.is_dir() and time.monotonic() < deadline:
        while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
            if msg.hWnd in windows and msg.message in (0x0100, 0x0101):
                events.append([windows[msg.hWnd], "down" if msg.message == 0x0100 else "up", msg.wParam])
            elif msg.message == WM_SNAPSHOT:
                # Posting this to the same GUI thread puts the snapshot after all previous key messages.
                pending = directory / "snapshot.tmp"
                pending.write_text(json.dumps(events))
                pending.rename(directory / f"snapshot-{msg.wParam}.json")
            user32.DispatchMessageW(ctypes.byref(msg))
        if launcher and (directory / "close-launcher").exists():
            (directory / "close-launcher").unlink()
            user32.DestroyWindow(launcher)
            launcher = None
            (directory / "closed").touch()
        if not launcher and (directory / "reopen-launcher").exists():
            launcher = open_window("Launcher", 320)
            windows[launcher] = "Replacement"
        time.sleep(0.01)
    if launcher:
        user32.DestroyWindow(launcher)
    user32.DestroyWindow(game)


def run_reentrant_input():
    from maa.controller import Win32Controller
    from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture
    from maa.resource import Resource
    from maa.tasker import Tasker

    observed = []
    clicks = []
    stop_jobs = []
    released = []

    @ctypes.WINFUNCTYPE(ctypes.c_ssize_t, w.HWND, w.UINT, w.WPARAM, w.LPARAM)
    def wnd_proc(hwnd, message, wparam, lparam):
        if message == 0x0100 and wparam == VK_F24:
            # SendMessage waits for this procedure on the window's thread.
            observed.append(controller.info.get("hwnd"))
        elif message == 0x0100 and wparam == VK_F23:
            stop_jobs.append(tasker.post_stop())
        elif message == 0x0101 and wparam == VK_F23:
            released.append(wparam)
        elif message == 0x0201:  # WM_LBUTTONDOWN
            clicks.append((lparam & 0xFFFF, (lparam >> 16) & 0xFFFF))
        return ctypes.windll.user32.DefWindowProcW(hwnd, message, wparam, lparam)

    with tempfile.TemporaryDirectory(prefix="MaaSendMessage-") as tmp:
        user32, Message, open_window = create_window_fixture(Path(tmp), wnd_proc)
        hwnd = open_window("Input", 160)
        controller = Win32Controller(hwnd, Capture.Null, Input.SendMessage, Input.SendMessage)
        assert controller.post_connection().wait().succeeded
        msg = Message()

        def pump_until(done):
            while not done():
                while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
                    user32.DispatchMessageW(ctypes.byref(msg))
                time.sleep(0.005)

        for job in (controller.post_key_down(VK_F24), controller.post_key_up(VK_F24), controller.post_click(37, 61)):
            pump_until(lambda: job.done)
            assert job.succeeded
        assert observed == [hwnd], observed
        assert clicks == [(37, 61)], clicks

        resource = Resource()
        tasker = Tasker()
        assert tasker.bind(resource, controller)
        tasker.post_task("Hold", {"Hold": {"action": "KeyDown", "key": VK_F23, "auto_up": True}})
        pump_until(lambda: stop_jobs and stop_jobs[0].done and released)
        assert stop_jobs[0].succeeded and released == [VK_F23]
        user32.DestroyWindow(hwnd)


@unittest.skipUnless(sys.platform == "win32", "requires the Win32 controller")
class Win32TargetFixture(unittest.TestCase):
    def setUp(self):
        from maa.resource import Resource

        directory = tempfile.TemporaryDirectory(prefix="MaaBindTarget-")
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.fixture_command = [sys.executable, str(Path(__file__).resolve()), "--fixture", str(self.root)]
        self.resource = Resource()

    def make_tasker(self, controller):
        from maa.tasker import Tasker

        self.assertTrue(controller.post_connection().wait().succeeded)
        tasker = Tasker()
        self.assertTrue(tasker.bind(self.resource, controller))
        self.assertTrue(tasker.inited)
        return tasker

    def wait_for_file(self, path):
        deadline = time.monotonic() + 5
        while not path.exists():
            self.assertLess(time.monotonic(), deadline, f"fixture did not write {path.name}")
            time.sleep(0.01)

    def start_fixture(self):
        process = subprocess.Popen(self.fixture_command)

        def close_fixture():
            process.terminate()
            process.wait(timeout=5)

        self.addCleanup(close_fixture)
        self.wait_for_file(self.root / "handles.json")
        return json.loads((self.root / "handles.json").read_text())

    def key_events(self):
        game = json.loads((self.root / "handles.json").read_text())["Game"]
        post = ctypes.windll.user32.PostMessageW
        post.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
        sequence = next(snapshot_ids)
        self.assertTrue(post(game, WM_SNAPSHOT, sequence, 0))
        path = self.root / f"snapshot-{sequence}.json"
        self.wait_for_file(path)
        return json.loads(path.read_text())

    def window(self, suffix, timeout=0):
        return {"win32": {"method": "Window", "window_regex": f"^{re.escape(self.root.name)}-{suffix}$"},
                "bind_timeout": timeout}

    @staticmethod
    def bind_target(tasker, params):
        from maa.pipeline import JActionType, JBindTarget

        detail = tasker.post_action(JActionType.BindTarget, JBindTarget(**params)).get(wait=True)
        return detail.nodes[0].action.success


class Win32TargetBindingTest(Win32TargetFixture):
    def test_null_window_preserves_desktop_without_capture(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture

        controller = Win32Controller(None, Capture.Null, Input.Seize, Input.Seize)
        tasker = self.make_tasker(controller)
        self.assertEqual(controller.info["target_state"], "Desktop")
        self.assertTrue(self.bind_target(tasker, {"win32": {"method": "Desktop"}}))

    def test_start_bind_and_replace_window(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture

        controller = Win32Controller(None, Capture.GDI, Input.PostMessage, Input.PostMessage)
        tasker = self.make_tasker(controller)
        session_uuid = controller.uuid
        self.assertTrue(controller.connected)
        self.assertEqual(controller.info["target_state"], "Unbound")
        self.assertTrue(controller.post_screencap().wait().failed)
        self.assertFalse(self.bind_target(tasker, self.window("Launcher")))

        pipeline = {
            "Launch": {"action": "StartApp", "package": subprocess.list2cmdline(self.fixture_command), "next": ["Bind"]},
            "Bind": {"action": {"type": "BindTarget", "param": self.window("Launcher", 15000)}, "next": ["Read"]},
            "Read": {"recognition": "ColorMatch", "lower": [0, 0, 0], "upper": [255, 255, 255], "roi": [0, 0, 16, 16]},
        }
        self.assertTrue(tasker.post_task("Launch", pipeline).wait().succeeded)
        self.assertEqual(controller.info["target_state"], "Window")
        old_hwnd = controller.info["hwnd"]
        old_size = controller.resolution
        old_shape = controller.cached_image.shape
        self.assertGreater(controller.cached_image.size, 0)
        self.assertTrue(self.bind_target(tasker, self.window("Launcher")))
        self.assertEqual(controller.resolution, old_size)
        self.assertEqual(controller.cached_image.shape, old_shape)

        wrong_class = self.window("Launcher")
        wrong_class["win32"]["class_regex"] = "^MaaNonexistentWindowClass$"
        for invalid in (self.window("Missing"), wrong_class, self.window("(Launcher|Game)"), {"win32": {"method": "Desktop"}}):
            with self.subTest(target=invalid):
                self.assertFalse(self.bind_target(tasker, invalid))
                self.assertEqual(controller.info["hwnd"], old_hwnd)
                self.assertEqual(controller.resolution, old_size)
                self.assertEqual(controller.cached_image.shape, old_shape)
                self.assertTrue(controller.post_screencap().wait().succeeded)

        self.assertTrue(controller.post_key_down(VK_F24).wait().succeeded)
        (self.root / "close-launcher").touch()
        self.wait_for_file(self.root / "closed")
        self.assertTrue(controller.connected)
        self.assertEqual(controller.info["target_state"], "Lost")
        self.assertTrue(controller.set_mouse_lock_follow(False))
        self.assertTrue(controller.post_key_up(VK_F23).wait().failed)
        self.assertTrue(controller.post_screencap().wait().failed)

        (self.root / "reopen-launcher").touch()
        self.assertTrue(self.bind_target(tasker, self.window("Launcher", 5000)))
        self.assertEqual(controller.resolution, (0, 0))
        self.assertTrue(controller.post_screencap().wait().succeeded)
        self.assertGreater(controller.resolution[0], old_size[0])
        self.assertEqual(controller.uuid, session_uuid)
        self.assertTrue(controller.post_key_down(VK_F23).wait().succeeded)
        self.assertTrue(controller.post_key_up(VK_F23).wait().succeeded)
        events = self.key_events()
        self.assertIn(["Replacement", "up", VK_F23], events)
        self.assertNotIn(["Replacement", "up", VK_F24], events)

    def test_same_target_preserves_legacy_gdi_image_and_held_key(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture

        handles = self.start_fixture()
        controller = Win32Controller(handles["Launcher"], Capture.GDI, Input.PostMessage, Input.PostMessage)
        tasker = self.make_tasker(controller)
        self.assertTrue(controller.post_screencap().wait().succeeded)
        image = controller.cached_image
        size = controller.resolution
        self.assertTrue(controller.post_key_down(VK_F24).wait().succeeded)
        self.assertTrue(self.bind_target(tasker, self.window("Launcher")))
        self.assertEqual(controller.resolution, size)
        self.assertTrue((controller.cached_image == image).all())
        self.assertEqual(self.key_events(), [["Launcher", "down", VK_F24]])
        self.assertTrue(controller.post_key_up(VK_F24).wait().succeeded)
        self.assertEqual(self.key_events().count(["Launcher", "up", VK_F24]), 1)

    def test_task_end_respects_auto_up_and_switch_releases_old_window(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture

        handles = self.start_fixture()
        controller = Win32Controller(handles["Launcher"], Capture.Null, Input.PostMessage, Input.PostMessage)
        tasker = self.make_tasker(controller)
        downs = {
            "Manual": {"action": "KeyDown", "key": VK_F23, "auto_up": False, "next": ["Auto"]},
            "Auto": {"action": "KeyDown", "key": VK_F24, "auto_up": True},
        }
        self.assertTrue(tasker.post_task("Manual", downs).wait().succeeded)
        self.assertEqual(self.key_events(), [
            ["Launcher", "down", VK_F23], ["Launcher", "down", VK_F24], ["Launcher", "up", VK_F24],
        ])

        pipeline = {
            "Hold": {"action": "KeyDown", "key": VK_F24, "auto_up": True, "next": ["Switch"]},
            "Switch": {"action": "BindTarget", **self.window("Game")},
        }
        self.assertTrue(tasker.post_task("Hold", pipeline).wait().succeeded)
        self.assertEqual(controller.info["hwnd"], handles["Game"])
        events = self.key_events()
        self.assertEqual(events.count(["Launcher", "up", VK_F23]), 1)
        self.assertEqual(events.count(["Launcher", "up", VK_F24]), 2)
        self.assertFalse(any(role == "Game" for role, _, _ in events))

    def test_switch_restores_minimized_printwindow_target(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture

        handles = self.start_fixture()
        hwnd = handles["Launcher"]
        controller = Win32Controller(hwnd, Capture.PrintWindow, Input.Null, Input.Null)
        tasker = self.make_tasker(controller)
        user32 = ctypes.windll.user32
        user32.ShowWindow.argtypes = [w.HWND, ctypes.c_int]
        user32.IsIconic.argtypes = [w.HWND]
        user32.ShowWindow(hwnd, 7)  # SW_SHOWMINNOACTIVE
        self.assertTrue(user32.IsIconic(hwnd))
        self.assertTrue(controller.post_screencap().wait().succeeded)
        self.assertFalse(user32.IsIconic(hwnd))
        self.assertTrue(self.bind_target(tasker, self.window("Game")))
        self.assertTrue(user32.IsIconic(hwnd))

    def test_stop_cancels_window_discovery(self):
        from maa.context import ContextEventSink
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture

        entered = threading.Event()
        cancelled = threading.Event()
        reached_next = threading.Event()

        class WaitEvents(ContextEventSink):
            def on_raw_notification(self, context, msg, details):
                if details.get("name") == "Wait":
                    if msg == "Node.Action.Starting":
                        entered.set()
                    elif msg == "Node.Action.Cancelled":
                        cancelled.set()
                elif details.get("name") == "Unexpected" and msg == "Node.Action.Starting":
                    reached_next.set()

        handles = self.start_fixture()
        controller = Win32Controller(handles["Launcher"], Capture.Null, Input.PostMessage, Input.PostMessage)
        tasker = self.make_tasker(controller)
        sink_id = tasker.add_context_sink(WaitEvents())
        self.addCleanup(tasker.remove_context_sink, sink_id)
        pipeline = {
            "Manual": {"action": "KeyDown", "key": VK_F23, "auto_up": False, "next": ["Auto"]},
            "Auto": {"action": "KeyDown", "key": VK_F24, "auto_up": True, "next": ["Wait"]},
            "Wait": {"action": "BindTarget", **self.window("Missing", 20000), "next": ["Unexpected"]},
            "Unexpected": {"action": "DoNothing"},
        }
        pending = tasker.post_task("Manual", pipeline)
        self.assertTrue(entered.wait(5))
        self.assertEqual(self.key_events(), [["Launcher", "down", VK_F23], ["Launcher", "down", VK_F24]])
        started = time.monotonic()
        self.assertTrue(tasker.post_stop().wait().succeeded)
        pending.wait()
        self.assertLess(time.monotonic() - started, 10)
        self.assertTrue(cancelled.is_set())
        self.assertFalse(reached_next.is_set())
        self.assertEqual(controller.info["hwnd"], handles["Launcher"])
        events = self.key_events()
        self.assertEqual(events.count(["Launcher", "up", VK_F23]), 0)
        self.assertEqual(events.count(["Launcher", "up", VK_F24]), 1)
        self.assertTrue(controller.post_key_up(VK_F23).wait().succeeded)
        self.assertEqual(self.key_events().count(["Launcher", "up", VK_F23]), 1)

    def test_send_message_can_query_its_controller(self):
        subprocess.run([sys.executable, str(Path(__file__).resolve()), "--reentrant-input"], check=True, timeout=25)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--fixture":
        run_window_fixture(Path(sys.argv[2]))
    elif sys.argv[1:] == ["--reentrant-input"]:
        run_reentrant_input()
    else:
        unittest.main()
