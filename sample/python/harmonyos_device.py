# python -m pip install maafw
# 要安装的包不是 `maa` ，是 `maafw` 不要装错了！
# Package to install is `maafw` not `maa`, don't install the wrong one!
#
# HarmonyOS (HDC) 最小设备发现与截图示例。
# The HarmonyOS controller does not ship hdc: install HarmonyOS Command Line
# Tools / DevEco Studio, or pass an explicit hdc path below.
#
# Minimal HarmonyOS (HDC) discovery + screencap sample.

from maa.controller import HarmonyOSController
from maa.toolkit import Toolkit


def main():
    # 留空表示自动搜索 hdc；也可传 "/path/to/hdc" 指定。
    # Leave empty to auto-search hdc, or pass "/path/to/hdc".
    specified_hdc = ""

    devices = Toolkit.find_harmonyos_devices(specified_hdc or None)
    if not devices:
        print("No HarmonyOS (HDC) device found. Is hdc installed and the device online?")
        return

    for device in devices:
        print(f"found: {device.name} -> {device.hdc_serial} ({device.hdc_path})")

    device = devices[0]
    controller = HarmonyOSController(
        hdc_path=device.hdc_path,
        hdc_serial=device.hdc_serial,
        screencap_methods=device.screencap_methods,
        input_methods=device.input_methods,
        config=device.config,
    )

    connected = controller.post_connection().wait().succeeded
    if not connected:
        print("connected: False")
        return
    print(f"connected: True, uuid: {controller.uuid}")

    if controller.post_screencap().wait().succeeded:
        image = controller.cached_image
        print(f"screencap: {image.shape[1]}x{image.shape[0]}")
    else:
        print("screencap failed")


if __name__ == "__main__":
    main()
