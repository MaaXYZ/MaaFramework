"""Rebind a DXGI window capture between two windows on the same desktop output."""

from concurrent.futures import ThreadPoolExecutor
import ctypes
from ctypes import wintypes
import threading
import unittest

from test_win32_target_binding import Win32TargetFixture


def animate_windows(windows, stop):
    # Desktop duplication produces no new frame on a static desktop.
    user32 = ctypes.windll.user32
    user32.GetDC.argtypes = [wintypes.HWND]
    user32.GetDC.restype = wintypes.HDC
    user32.InvertRect.argtypes = [wintypes.HDC, ctypes.POINTER(wintypes.RECT)]
    user32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
    rect = wintypes.RECT(0, 0, 24, 24)
    while not stop.wait(0.03):
        for hwnd in windows:
            dc = user32.GetDC(hwnd)
            if dc:
                user32.InvertRect(dc, ctypes.byref(rect))
                user32.ReleaseDC(hwnd, dc)


class Win32TargetDxgiTest(Win32TargetFixture):
    def test_rebind_windows_on_same_output(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture
        from maa.tasker import Tasker

        windows = self.start_fixture()
        stop = threading.Event()
        with ThreadPoolExecutor(max_workers=1) as executor:
            animation = executor.submit(animate_windows, windows.values(), stop)
            try:
                controller = Win32Controller(windows["Game"], Capture.DXGI_DesktopDup_Window, Input.Null, Input.Null)
                if not controller.post_connection().wait().succeeded:
                    self.skipTest("DXGI desktop duplication unavailable on this desktop")
                self.assertTrue(controller.post_screencap().wait().succeeded)
                game_size = controller.resolution
                tasker = Tasker()
                self.assertTrue(tasker.bind(self.resource, controller))

                self.assertTrue(self.bind_target(tasker, self.window("Launcher")))
                self.assertEqual(controller.info["hwnd"], windows["Launcher"])
                self.assertTrue(controller.post_screencap().wait().succeeded)
                self.assertGreater(controller.resolution[0], game_size[0])
                self.assertTrue(self.bind_target(tasker, self.window("Game")))
                self.assertTrue(controller.post_screencap().wait().succeeded)
                self.assertEqual(controller.resolution, game_size)
            finally:
                stop.set()
                animation.result()


if __name__ == "__main__":
    unittest.main()
