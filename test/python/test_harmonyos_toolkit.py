import unittest
from pathlib import Path

from maa.library import Library
from maa.toolkit import HarmonyOSDevice, Toolkit


class HarmonyOSToolkitTest(unittest.TestCase):
    def test_symbols_available(self):
        self.assertTrue(hasattr(Library.toolkit(), "MaaToolkitHarmonyOSDeviceListCreate"))
        self.assertTrue(hasattr(Library.toolkit(), "MaaToolkitHarmonyOSDeviceFind"))
        self.assertTrue(hasattr(Library.toolkit(), "MaaToolkitHarmonyOSDeviceFindSpecified"))
        self.assertTrue(hasattr(Library.toolkit(), "MaaToolkitHarmonyOSDeviceGetHdcSerial"))
        self.assertTrue(hasattr(Toolkit, "find_harmonyos_devices"))

    def test_missing_hdc_returns_empty_list(self):
        # A nonexistent hdc path is "hdc unavailable": the Python layer mirrors
        # find_adb_devices and returns an empty list instead of raising.
        self.assertEqual(Toolkit.find_harmonyos_devices("__maa_definitely_missing_hdc__"), [])

    def test_device_dataclass_fields(self):
        device = HarmonyOSDevice(
            name="CHZ-AL00 (10.10.10.141:5555)",
            hdc_path=Path("/opt/hdc"),
            hdc_serial="10.10.10.141:5555",
            screencap_methods=3,
            input_methods=1,
            config={},
        )
        self.assertEqual(device.hdc_serial, "10.10.10.141:5555")
        self.assertEqual(device.screencap_methods, 3)
        self.assertEqual(device.config, {})


if __name__ == "__main__":
    unittest.main()
