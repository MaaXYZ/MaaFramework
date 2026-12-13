import os
import subprocess
import sys
import unittest


@unittest.skipUnless(sys.platform == "win32", "requires the Win32 controller")
class Win32TargetBindingTest(unittest.TestCase):
    def test_connect_before_window_and_switch_target(self):
        from maa.controller import Win32Controller
        from maa.define import MaaWin32InputMethodEnum as Input, MaaWin32ScreencapMethodEnum as Capture
        from maa.pipeline import JActionType, JBindTarget
        from maa.resource import Resource
        from maa.tasker import Tasker

        controller = Win32Controller(None, Capture.GDI, Input.Null, Input.Null)
        self.assertTrue(controller.post_connection().wait().succeeded)
        resource = Resource()
        tasker = Tasker()
        self.assertTrue(tasker.bind(resource, controller))
        prefix = f"MaaBindTarget-{os.getpid()}"

        def bind(suffix, timeout):
            param = JBindTarget(win32={"method": "Window", "window_regex": f"^{prefix}-{suffix}$"}, bind_timeout=timeout)
            return tasker.post_action(JActionType.BindTarget, param).get(wait=True).nodes[0].action.success

        heights = []
        for suffix, message in (("First", "First window"), ("Second", "\n".join(["Second window"] * 8))):
            process = subprocess.Popen([
                sys.executable, "-c",
                "import ctypes, sys\nctypes.windll.user32.MessageBoxW(0, sys.argv[1], sys.argv[2], 0)",
                message, f"{prefix}-{suffix}",
            ])
            self.addCleanup(process.wait, 5)
            self.addCleanup(process.terminate)
            self.assertTrue(bind(suffix, 5000))
            self.assertTrue(controller.post_screencap().wait().succeeded)
            heights.append(controller.resolution[1])

        self.assertGreater(heights[1], heights[0])
        self.assertFalse(bind("Missing", 0))
        self.assertTrue(controller.post_screencap().wait().succeeded)
        self.assertEqual(controller.resolution[1], heights[1])
