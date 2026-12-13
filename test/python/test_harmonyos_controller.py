import unittest

from maa.controller import HarmonyOSController
from maa.define import (
    MaaHarmonyOSInputMethodEnum,
    MaaHarmonyOSScreencapMethodEnum,
)
from maa.library import Library


class HarmonyOSControllerTest(unittest.TestCase):
    def test_creation_failures(self):
        self.assertTrue(hasattr(Library.framework(), "MaaHarmonyOSControllerCreate"))
        with self.assertRaises(RuntimeError):
            HarmonyOSController("__maa_definitely_missing_hdc__", "offline-test-device", screencap_methods=1 << 63)
        with self.assertRaises(RuntimeError):
            HarmonyOSController("__maa_definitely_missing_hdc__", "offline-test-device", config=[])

    def test_offline_behavior(self):
        self.assertTrue(hasattr(Library.framework(), "MaaHarmonyOSControllerCreate"))
        self.assertEqual(
            MaaHarmonyOSScreencapMethodEnum.Default,
            MaaHarmonyOSScreencapMethodEnum.SnapshotDisplayAndRecv
            | MaaHarmonyOSScreencapMethodEnum.ScreenCap,
        )
        self.assertEqual(MaaHarmonyOSInputMethodEnum.Default, MaaHarmonyOSInputMethodEnum.HdcShell)

        controller = HarmonyOSController("__maa_definitely_missing_hdc__", "offline-test-device", config=None)
        self.assertFalse(controller.connected)
        self.assertEqual(controller.info["type"], "harmonyos")
        self.assertTrue(controller.post_connection().wait().failed)
        self.assertFalse(controller.connected)
        self.assertTrue(controller.post_inactive().wait().succeeded)
