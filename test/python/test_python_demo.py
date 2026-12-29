import ctypes
import runpy
import unittest
from contextlib import ExitStack
from pathlib import Path
from unittest.mock import call, patch

from maa.toolkit import AdbDevice, DesktopWindow

DEMO = Path(__file__).resolve().parents[2] / "sample/python/demo1.py"


class PythonDemoTest(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.toolkit = stack.enter_context(patch("maa.toolkit.Toolkit"))
        self.adb = stack.enter_context(
            patch("maa.controller.AdbController", autospec=True)
        )
        self.win32 = stack.enter_context(
            patch("maa.controller.Win32Controller", autospec=True)
        )
        self.resource = stack.enter_context(patch("maa.resource.Resource")).return_value
        self.tasker = stack.enter_context(patch("maa.tasker.Tasker")).return_value
        self.toolkit.find_adb_devices.return_value = []
        self.toolkit.find_desktop_windows.return_value = []
        self.main = runpy.run_path(str(DEMO))["main"]

    def assert_demo_input(self, controller):
        self.assertEqual(controller.post_click.call_args_list, [call(100, 200)] * 2)
        controller.post_input_text.assert_called_once_with("Hello MAA!")

    def test_adb_does_not_require_a_desktop_window(self):
        self.toolkit.find_adb_devices.return_value = [
            AdbDevice("demo", Path("adb"), "localhost:5555", 1, 2, {})
        ]
        self.main()

        self.toolkit.find_desktop_windows.assert_not_called()
        self.win32.assert_not_called()
        self.adb.return_value.post_connection.assert_called_once_with()
        self.resource.post_bundle.assert_called_once_with(DEMO.parents[1] / "resource")
        self.tasker.bind.assert_called_once_with(self.resource, self.adb.return_value)
        self.assert_demo_input(self.adb.return_value)

    def test_win32_does_not_require_an_adb_device(self):
        window = DesktopWindow(ctypes.c_void_p(123), "demo", "title")
        self.toolkit.find_desktop_windows.return_value = [window]
        self.main(use_win32=True)

        self.toolkit.find_adb_devices.assert_not_called()
        self.adb.assert_not_called()
        self.assertEqual(self.win32.call_args.kwargs["hWnd"], window.hwnd)
        self.win32.return_value.post_connection.assert_called_once_with()
        self.tasker.bind.assert_called_once_with(self.resource, self.win32.return_value)
        self.assert_demo_input(self.win32.return_value)

    def test_missing_device_does_not_fall_back_to_a_window(self):
        with self.assertRaisesRegex(SystemExit, "No ADB device found"):
            self.main()

        self.toolkit.find_desktop_windows.assert_not_called()
        self.adb.assert_not_called()
        self.win32.assert_not_called()

    def test_missing_window_does_not_fall_back_to_adb(self):
        with self.assertRaisesRegex(SystemExit, "No window found"):
            self.main(use_win32=True)

        self.toolkit.find_adb_devices.assert_not_called()
        self.adb.assert_not_called()
        self.win32.assert_not_called()

    def test_failed_connection_stops_before_input(self):
        self.toolkit.find_adb_devices.return_value = [
            AdbDevice("demo", Path("adb"), "localhost:5555", 1, 2, {})
        ]
        job = self.adb.return_value.post_connection.return_value
        job.wait.return_value.succeeded = False
        with self.assertRaisesRegex(SystemExit, "Failed to connect"):
            self.main()

        self.adb.return_value.post_click.assert_not_called()
        self.adb.return_value.post_input_text.assert_not_called()
        self.tasker.bind.assert_not_called()


if __name__ == "__main__":
    unittest.main()
