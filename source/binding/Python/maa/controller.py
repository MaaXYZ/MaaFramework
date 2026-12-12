import ctypes
import json
import os
import traceback
import warnings
from abc import abstractmethod
from collections.abc import Sequence
from ctypes import c_int32
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Optional, Union

import numpy

from .buffer import ImageBuffer, StringBuffer
from .define import *
from .event_sink import EventSink, NotificationType
from .job import Job, JobWithResult
from .library import Library

__all__ = [
    "AdbController",
    "BrowserController",
    "HarmonyOSController",
    "DbgController",
    "ReplayController",
    "RecordController",
    "PlayCoverController",
    "Win32Controller",
    "KWinController",
    "GamepadController",
    "WlRootsController",
    "LinuxController",
    "AndroidNativeController",
    "IOSController",
    "IpcController",
    "CustomController",
]


class Controller:
    _handle: MaaControllerHandle = MaaControllerHandle()
    _own: bool

    def __init__(
        self,
        handle: Optional[MaaControllerHandle] = None,
    ):
        self._set_api_properties()

        if handle:
            self._handle = handle
            self._own = False
        else:
            # set handle by child class
            self._own = True

    def __del__(self):
        if self._handle and self._own:
            Library.framework().MaaControllerDestroy(self._handle)

    def post_connection(self) -> Job:
        """异步连接设备 / Asynchronously connect device

        这是一个异步操作，会立即返回一个 Job 对象
        This is an asynchronous operation that immediately returns a Job object

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        ctrl_id = Library.framework().MaaControllerPostConnection(self._handle)
        return self._gen_ctrl_job(ctrl_id)

    def post_click(self, x: int, y: int, contact: int = 0, pressure: int = 1) -> Job:
        """异步点击 / Asynchronously click

        这是一个异步操作，会立即返回一个 Job 对象
        This is an asynchronous operation that immediately returns a Job object

        Args:
            x: x 坐标 / x coordinate
            y: y 坐标 / y coordinate
            contact: 触点编号 (Adb: 手指编号; Android Native: 手指编号 0–15; Win32: 鼠标按键 0:左键, 1:右键, 2:中键)
            Contact number (Adb: finger number; Android Native: finger id 0–15; Win32: mouse
            button 0:left, 1:right, 2:middle)
            pressure: 触点力度 / Contact pressure

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        ctrl_id = Library.framework().MaaControllerPostClickV2(self._handle, x, y, contact, pressure)
        return self._gen_ctrl_job(ctrl_id)

    def post_swipe(
        self,
        x1: int,
        y1: int,
        x2: int,
        y2: int,
        duration: int,
        contact: int = 0,
        pressure: int = 1,
    ) -> Job:
        """滑动 / Swipe

        Args:
            x1: 起点 x 坐标 / Start x coordinate
            y1: 起点 y 坐标 / Start y coordinate
            x2: 终点 x 坐标 / End x coordinate
            y2: 终点 y 坐标 / End y coordinate
            duration: 滑动时长(毫秒) / Swipe duration in milliseconds
            contact: 触点编号 (Adb: 手指编号; Android Native: 手指编号 0–15; Win32: 鼠标按键 0:左键, 1:右键, 2:中键)
            Contact number (Adb: finger number; Android Native: finger id 0–15; Win32: mouse
            button 0:left, 1:right, 2:middle)
            pressure: 触点力度 / Contact pressure

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostSwipeV2(
            self._handle, x1, y1, x2, y2, duration, contact, pressure
        )
        return self._gen_ctrl_job(ctrl_id)

    def post_press_key(self, key: int) -> Job:
        """
        Deprecated: Use post_click_key instead.
        """
        return self.post_click_key(key)

    def post_click_key(self, key: int) -> Job:
        """单击按键 / Click key

        Args:
            key: 虚拟键码 / Virtual key code

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostClickKey(self._handle, key)
        return self._gen_ctrl_job(ctrl_id)

    def post_key_down(self, key: int) -> Job:
        """按下键 / Key down

        Args:
            key: 虚拟键码 / Virtual key code

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostKeyDown(self._handle, key)
        return self._gen_ctrl_job(ctrl_id)

    def post_key_up(self, key: int) -> Job:
        """抬起键 / Key up

        Args:
            key: 虚拟键码 / Virtual key code

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostKeyUp(self._handle, key)
        return self._gen_ctrl_job(ctrl_id)

    def post_input_text(self, text: str) -> Job:
        """输入文本 / Input text

        Args:
            text: 要输入的文本 / Text to input

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostInputText(self._handle, text.encode())
        return self._gen_ctrl_job(ctrl_id)

    def post_start_app(self, intent: str) -> Job:
        """启动应用 / Start app

        Args:
            intent: 目标应用 (Adb 控制器: package name 或 activity)
            Target app (Adb controller: package name or activity)

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostStartApp(self._handle, intent.encode())
        return self._gen_ctrl_job(ctrl_id)

    def post_stop_app(self, intent: str) -> Job:
        """关闭应用 / Stop app

        Args:
            intent: 目标应用 (Adb 控制器: package name) / Target app (Adb controller: package name)

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostStopApp(self._handle, intent.encode())
        return self._gen_ctrl_job(ctrl_id)

    def post_touch_down(self, x: int, y: int, contact: int = 0, pressure: int = 1) -> Job:
        """按下 / Touch down

        Args:
            x: x 坐标 / x coordinate
            y: y 坐标 / y coordinate
            contact: 触点编号 (Adb: 手指编号; Android Native: 手指编号 0–15; Win32: 鼠标按键 0:左键, 1:右键, 2:中键)
            Contact number (Adb: finger number; Android Native: finger id 0–15; Win32: mouse
            button 0:left, 1:right, 2:middle)
            pressure: 触点力度 / Contact pressure

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostTouchDown(self._handle, contact, x, y, pressure)
        return self._gen_ctrl_job(ctrl_id)

    def post_touch_move(self, x: int, y: int, contact: int = 0, pressure: int = 1) -> Job:
        """移动 / Move

        Args:
            x: x 坐标 / x coordinate
            y: y 坐标 / y coordinate
            contact: 触点编号 (Adb: 手指编号; Android Native: 手指编号 0–15; Win32: 鼠标按键 0:左键, 1:右键, 2:中键)
            Contact number (Adb: finger number; Android Native: finger id 0–15; Win32: mouse
            button 0:left, 1:right, 2:middle)
            pressure: 触点力度 / Contact pressure

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostTouchMove(self._handle, contact, x, y, pressure)
        return self._gen_ctrl_job(ctrl_id)

    def post_touch_up(self, contact: int = 0) -> Job:
        """抬起 / Touch up

        Args:
            contact: 触点编号 (Adb: 手指编号; Android Native: 手指编号 0–15; Win32: 鼠标按键 0:左键, 1:右键, 2:中键)
            Contact number (Adb: finger number; Android Native: finger id 0–15; Win32: mouse
            button 0:left, 1:right, 2:middle)

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostTouchUp(self._handle, contact)
        return self._gen_ctrl_job(ctrl_id)

    def post_relative_move(self, dx: int, dy: int) -> Job:
        """异步执行一次相对位移 (当前仅 Win32 controller 支持)
        Asynchronously execute a relative movement (Currently only supported by Win32 controller)

        Args:
            dx: x 方向移动偏移 / x axis offset
            dy: y 方向移动偏移 / y axis offset

        Returns:
            Job: 作业对象 / Job object
        """
        ctrl_id = Library.framework().MaaControllerPostRelativeMove(self._handle, dx, dy)
        return self._gen_ctrl_job(ctrl_id)

    def set_mouse_lock_follow(self, enabled: bool) -> bool:
        """设置鼠标锁定跟随模式 (Win32 controller) / Set mouse lock follow mode (Win32 controller)

        Args:
            enabled: 是否开启 / Whether to enable

        Returns:
            bool: 是否设置成功 / Whether the setting was successful

        Note:
            适用于 TPS/FPS 等在后台锁定鼠标的游戏 / For TPS/FPS games that lock the mouse in the background
        """
        c_enabled = ctypes.c_bool(enabled)
        return Library.framework().MaaControllerSetOption(
            self._handle,
            MaaCtrlOptionEnum.MouseLockFollow,
            ctypes.byref(c_enabled),
            ctypes.sizeof(c_enabled),
        )

    def set_background_managed_keys(self, keys: Sequence[int]) -> bool:
        key_array = (ctypes.c_int32 * len(keys))(*keys)
        return Library.framework().MaaControllerSetOption(
            self._handle,
            MaaCtrlOptionEnum.BackgroundManagedKeys,
            key_array,
            ctypes.sizeof(key_array),
        )

    def post_scroll(self, dx: int, dy: int) -> Job:
        """滚动 / Scroll

        Args:
            dx: 水平滚动距离，正值向右滚动，负值向左滚动
            Horizontal scroll distance, positive for right, negative for left
            dy: 垂直滚动距离，正值向上滚动，负值向下滚动 / Vertical scroll distance, positive for up, negative for down

        Returns:
            Job: 作业对象 / Job object

        Note:
            Win32、macOS、浏览器和实现了 scroll 的自定义控制器支持滚动操作
            Win32, macOS, Browser and custom controllers implementing scroll support this operation
            建议使用 120 的整数倍（WHEEL_DELTA）以获得最佳兼容性 / Using multiples of 120 (WHEEL_DELTA) is recommended
        """
        ctrl_id = Library.framework().MaaControllerPostScroll(self._handle, dx, dy)
        return self._gen_ctrl_job(ctrl_id)

    def post_screencap(self) -> JobWithResult[numpy.ndarray]:
        """截图 / Screenshot

        Returns:
            JobWithResult: 作业对象，可通过 result 获取截图 / Job object, can get screenshot via result
        """
        ctrl_id = Library.framework().MaaControllerPostScreencap(self._handle)
        return JobWithResult(
            ctrl_id,
            self._status,
            self._wait,
            self._get_screencap,
        )

    @property
    def cached_image(self) -> numpy.ndarray:
        """获取最新一次截图 / Get the latest screenshot

        Returns:
            numpy.ndarray: 截图图像 / Screenshot image

        Raises:
            RuntimeError: 如果获取失败

        Note:
            返回的图像是经过缩放的，尺寸根据截图目标尺寸设置（长边/短边）而定，可能与设备原始分辨率不同。
            使用 resolution 属性可获取设备的原始（未缩放）分辨率。

            The returned image is scaled according to the screenshot target size settings (long side
            short side).
            The image dimensions may differ from the raw device resolution.
            Use the resolution property to get the raw (unscaled) device resolution.
        """
        image_buffer = ImageBuffer()
        if not Library.framework().MaaControllerCachedImage(self._handle, image_buffer._handle):
            raise RuntimeError("Failed to get cached image.")
        return image_buffer.get()

    def post_shell(self, cmd: str, timeout: int = 20000) -> JobWithResult[str]:
        """执行 shell 命令 (仅 ADB 控制器) / Execute shell command (ADB only)

        Args:
            cmd: shell 命令 / shell command
            timeout: 超时时间（毫秒），默认 20000，设置为 -1 表示无限等待
            Timeout in milliseconds, default 20000, set to -1 for infinite wait

        Returns:
            JobWithResult: 作业对象，可通过 result 获取命令输出 / Job object, can get output via result
        """
        ctrl_id = Library.framework().MaaControllerPostShell(self._handle, cmd.encode("utf-8"), timeout)
        return JobWithResult(
            ctrl_id,
            self._status,
            self._wait,
            self._get_shell_output,
        )

    def post_inactive(self) -> Job:
        """设置控制器为不活跃状态 / Set controller to inactive state

        对于 Win32 控制器，这会恢复窗口位置（取消置顶）并解除输入阻断。
        浏览器控制器会断开调试连接，保留标签页。

        For Win32 controllers, this restores window position (removes topmost) and unblocks user
        input.
        Browser controllers disconnect the debugger and leave the tab open.

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        ctrl_id = Library.framework().MaaControllerPostInactive(self._handle)
        return self._gen_ctrl_job(ctrl_id)

    @property
    def shell_output(self) -> str:
        """获取最近一次 shell 命令输出 / Get the latest shell command output

        Returns:
            str: shell 命令输出 / shell command output

        Raises:
            RuntimeError: 如果获取失败
        """
        string_buffer = StringBuffer()
        if not Library.framework().MaaControllerGetShellOutput(self._handle, string_buffer._handle):
            raise RuntimeError("Failed to get shell output.")
        return string_buffer.get()

    @property
    def connected(self) -> bool:
        """判断是否已连接 / Check if connected

        Returns:
            bool: 是否已连接 / Whether connected
        """
        return bool(Library.framework().MaaControllerConnected(self._handle))

    @property
    def uuid(self) -> str:
        """获取设备 uuid / Get device uuid

        Returns:
            str: 设备 uuid / Device uuid

        Raises:
            RuntimeError: 如果获取失败
        """
        buffer = StringBuffer()
        if not Library.framework().MaaControllerGetUuid(self._handle, buffer._handle):
            raise RuntimeError("Failed to get UUID.")
        return buffer.get()

    @property
    def info(self) -> dict[str, Any]:
        """获取控制器信息 / Get controller information

        Returns:
            Dict[str, Any]: 控制器信息，包含类型、构造参数等
            Controller information including type, constructor parameters, etc.

        Raises:
            RuntimeError: 如果获取失败
        """
        buffer = StringBuffer()
        if not Library.framework().MaaControllerGetInfo(self._handle, buffer._handle):
            raise RuntimeError("Failed to get controller info.")
        return json.loads(buffer.get())

    @property
    def resolution(self) -> tuple[int, int]:
        """获取设备原始（未缩放）分辨率 / Get the raw (unscaled) device resolution

        Returns:
            Tuple[int, int]: (宽度, 高度)，获取失败时返回 (0, 0) / (width, height), returns (0, 0) on failure

        Note:
            返回的是设备屏幕的实际分辨率，未经任何缩放处理。
            而通过 cached_image 获取的截图是经过缩放的，其尺寸可能与此原始分辨率不同。
            需要在首次截图后才能获取到有效值，否则返回 (0, 0)。

            This returns the actual device screen resolution before any scaling.
            The screenshot obtained via cached_image is scaled according to the screenshot target
            size settings,
            so its dimensions may differ from this raw resolution.
            Valid values are only available after the first screenshot is taken, otherwise returns
            (0, 0).
        """
        width = ctypes.c_int32()
        height = ctypes.c_int32()
        if not Library.framework().MaaControllerGetResolution(self._handle, ctypes.byref(width), ctypes.byref(height)):
            return (0, 0)
        return (width.value, height.value)

    def set_screenshot_target_long_side(self, long_side: int) -> bool:
        """设置截图缩放长边到指定长度 / Set screenshot scaling long side to specified length

        Args:
            long_side: 长边长度 / Long side length

        Returns:
            bool: 是否成功 / Whether successful
        """
        cint = ctypes.c_int32(long_side)
        return bool(
            Library.framework().MaaControllerSetOption(
                self._handle,
                MaaOption(MaaCtrlOptionEnum.ScreenshotTargetLongSide),
                ctypes.pointer(cint),
                ctypes.sizeof(ctypes.c_int32),
            )
        )

    def set_screenshot_target_short_side(self, short_side: int) -> bool:
        """设置截图缩放短边到指定长度 / Set screenshot scaling short side to specified length

        Args:
            short_side: 短边长度 / Short side length

        Returns:
            bool: 是否成功 / Whether successful
        """
        cint = ctypes.c_int32(short_side)
        return bool(
            Library.framework().MaaControllerSetOption(
                self._handle,
                MaaOption(MaaCtrlOptionEnum.ScreenshotTargetShortSide),
                ctypes.pointer(cint),
                ctypes.sizeof(ctypes.c_int32),
            )
        )

    def set_screenshot_target_expand(self, width: int, height: int) -> bool:
        """以 Unity Canvas Scaler 的 Expand 语义按参考分辨率缩放截图 /
        Scale screenshot to reference (width, height) using Unity Expand semantics

        scale = max(width / raw_width, height / raw_height)，保持源宽高比，
        输出两边均 >= 参考。与长/短边模式互斥。

        Args:
            width: 参考宽 / Reference width
            height: 参考高 / Reference height

        Returns:
            bool: 是否成功 / Whether successful
        """
        arr = (ctypes.c_int32 * 2)(width, height)
        return bool(
            Library.framework().MaaControllerSetOption(
                self._handle,
                MaaOption(MaaCtrlOptionEnum.ScreenshotTargetExpand),
                arr,
                ctypes.sizeof(arr),
            )
        )

    def set_screenshot_use_raw_size(self, enable: bool) -> bool:
        """设置截图不缩放 / Set screenshot use raw size without scaling

        注意：此选项可能导致在不同分辨率的设备上坐标不正确
        Note: This option may cause incorrect coordinates on devices with different resolutions

        Args:
            enable: 是否启用 / Whether to enable

        Returns:
            bool: 是否成功 / Whether successful
        """
        cbool = MaaBool(enable)
        return bool(
            Library.framework().MaaControllerSetOption(
                self._handle,
                MaaOption(MaaCtrlOptionEnum.ScreenshotUseRawSize),
                ctypes.pointer(cbool),
                ctypes.sizeof(MaaBool),
            )
        )

    def set_screenshot_resize_method(self, method: int) -> bool:
        """设置截图缩放插值方法 / Set screenshot resize interpolation method

        值对应 cv::InterpolationFlags / Value corresponds to cv::InterpolationFlags:
          INTER_NEAREST=0, INTER_LINEAR=1, INTER_CUBIC=2, INTER_AREA=3, INTER_LANCZOS4=4

        Args:
            method: 插值方法 / Interpolation method (default: 3, INTER_AREA)

        Returns:
            bool: 是否成功 / Whether successful
        """
        cint = ctypes.c_int32(method)
        return bool(
            Library.framework().MaaControllerSetOption(
                self._handle,
                MaaOption(MaaCtrlOptionEnum.ScreenshotResizeMethod),
                ctypes.pointer(cint),
                ctypes.sizeof(ctypes.c_int32),
            )
        )

    _sink_holder: dict[int, "ControllerEventSink"] = {}

    def add_sink(self, sink: "ControllerEventSink") -> Optional[int]:
        """添加控制器事件监听器 / Add controller event listener

        Args:
            sink: 事件监听器 / Event sink

        Returns:
            Optional[int]: 监听器 id，失败返回 None / Listener id, or None if failed
        """
        sink_id = int(Library.framework().MaaControllerAddSink(self._handle, *EventSink._gen_c_param(sink)))
        if sink_id == MaaInvalidId:
            return None

        self._sink_holder[sink_id] = sink
        return sink_id

    def remove_sink(self, sink_id: int) -> None:
        """移除控制器事件监听器 / Remove controller event listener

        Args:
            sink_id: 监听器 id / Listener id
        """
        Library.framework().MaaControllerRemoveSink(self._handle, sink_id)
        self._sink_holder.pop(sink_id)

    def clear_sinks(self) -> None:
        """清除所有控制器事件监听器 / Clear all controller event listeners"""
        Library.framework().MaaControllerClearSinks(self._handle)

    ### private ###

    def _status(self, maaid: int) -> MaaStatus:
        return Library.framework().MaaControllerStatus(self._handle, maaid)

    def _wait(self, maaid: int) -> MaaStatus:
        return Library.framework().MaaControllerWait(self._handle, maaid)

    def _get_screencap(self, _: int) -> numpy.ndarray:
        return self.cached_image

    def _get_shell_output(self, _: int) -> str:
        return self.shell_output

    def _gen_ctrl_job(self, ctrlid: MaaCtrlId) -> Job:
        return Job(
            ctrlid,
            self._status,
            self._wait,
        )

    _api_properties_initialized: bool = False

    @staticmethod
    def _set_api_properties():
        if Controller._api_properties_initialized:
            return

        with Library._api_lock:
            if Controller._api_properties_initialized:
                return

            Controller._assign_api_properties()
            Controller._api_properties_initialized = True

    @staticmethod
    def _assign_api_properties() -> None:
        Library.framework().MaaControllerDestroy.restype = None
        Library.framework().MaaControllerDestroy.argtypes = [MaaControllerHandle]

        Library.framework().MaaControllerSetOption.restype = MaaBool
        Library.framework().MaaControllerSetOption.argtypes = [
            MaaControllerHandle,
            MaaCtrlOption,
            MaaOptionValue,
            MaaOptionValueSize,
        ]

        Library.framework().MaaControllerPostConnection.restype = MaaCtrlId
        Library.framework().MaaControllerPostConnection.argtypes = [MaaControllerHandle]

        Library.framework().MaaControllerPostClick.restype = MaaCtrlId
        Library.framework().MaaControllerPostClick.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostClickV2.restype = MaaCtrlId
        Library.framework().MaaControllerPostClickV2.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostSwipe.restype = MaaCtrlId
        Library.framework().MaaControllerPostSwipe.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostSwipeV2.restype = MaaCtrlId
        Library.framework().MaaControllerPostSwipeV2.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostClickKey.restype = MaaCtrlId
        Library.framework().MaaControllerPostClickKey.argtypes = [
            MaaControllerHandle,
            c_int32,
        ]

        Library.framework().MaaControllerPostKeyDown.restype = MaaCtrlId
        Library.framework().MaaControllerPostKeyDown.argtypes = [
            MaaControllerHandle,
            c_int32,
        ]
        Library.framework().MaaControllerPostKeyUp.restype = MaaCtrlId
        Library.framework().MaaControllerPostKeyUp.argtypes = [
            MaaControllerHandle,
            c_int32,
        ]
        Library.framework().MaaControllerPostInputText.restype = MaaCtrlId
        Library.framework().MaaControllerPostInputText.argtypes = [
            MaaControllerHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaControllerPostScreencap.restype = MaaCtrlId
        Library.framework().MaaControllerPostScreencap.argtypes = [
            MaaControllerHandle,
        ]

        Library.framework().MaaControllerPostStartApp.restype = MaaCtrlId
        Library.framework().MaaControllerPostStartApp.argtypes = [
            MaaControllerHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaControllerPostStopApp.restype = MaaCtrlId
        Library.framework().MaaControllerPostStopApp.argtypes = [
            MaaControllerHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaControllerPostTouchDown.restype = MaaCtrlId
        Library.framework().MaaControllerPostTouchDown.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostTouchMove.restype = MaaCtrlId
        Library.framework().MaaControllerPostTouchMove.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostTouchUp.restype = MaaCtrlId
        Library.framework().MaaControllerPostTouchUp.argtypes = [
            MaaControllerHandle,
            c_int32,
        ]

        Library.framework().MaaControllerPostRelativeMove.restype = MaaCtrlId
        Library.framework().MaaControllerPostRelativeMove.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostScroll.restype = MaaCtrlId
        Library.framework().MaaControllerPostScroll.argtypes = [
            MaaControllerHandle,
            c_int32,
            c_int32,
        ]

        Library.framework().MaaControllerPostInactive.restype = MaaCtrlId
        Library.framework().MaaControllerPostInactive.argtypes = [
            MaaControllerHandle,
        ]

        Library.framework().MaaControllerPostShell.restype = MaaCtrlId
        Library.framework().MaaControllerPostShell.argtypes = [
            MaaControllerHandle,
            ctypes.c_char_p,
            ctypes.c_int64,
        ]

        Library.framework().MaaControllerGetShellOutput.restype = MaaBool
        Library.framework().MaaControllerGetShellOutput.argtypes = [
            MaaControllerHandle,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaControllerStatus.restype = MaaStatus
        Library.framework().MaaControllerStatus.argtypes = [
            MaaControllerHandle,
            MaaCtrlId,
        ]

        Library.framework().MaaControllerWait.restype = MaaStatus
        Library.framework().MaaControllerWait.argtypes = [
            MaaControllerHandle,
            MaaCtrlId,
        ]

        Library.framework().MaaControllerConnected.restype = MaaBool
        Library.framework().MaaControllerConnected.argtypes = [MaaControllerHandle]

        Library.framework().MaaControllerCachedImage.restype = MaaBool
        Library.framework().MaaControllerCachedImage.argtypes = [
            MaaControllerHandle,
            MaaImageBufferHandle,
        ]

        Library.framework().MaaControllerGetUuid.restype = MaaBool
        Library.framework().MaaControllerGetUuid.argtypes = [
            MaaControllerHandle,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaControllerGetResolution.restype = MaaBool
        Library.framework().MaaControllerGetResolution.argtypes = [
            MaaControllerHandle,
            ctypes.POINTER(ctypes.c_int32),
            ctypes.POINTER(ctypes.c_int32),
        ]

        Library.framework().MaaControllerGetInfo.restype = MaaBool
        Library.framework().MaaControllerGetInfo.argtypes = [
            MaaControllerHandle,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaControllerAddSink.restype = MaaSinkId
        Library.framework().MaaControllerAddSink.argtypes = [
            MaaControllerHandle,
            MaaEventCallback,
            ctypes.c_void_p,
        ]

        Library.framework().MaaControllerRemoveSink.restype = None
        Library.framework().MaaControllerRemoveSink.argtypes = [
            MaaControllerHandle,
            MaaSinkId,
        ]

        Library.framework().MaaControllerClearSinks.restype = None
        Library.framework().MaaControllerClearSinks.argtypes = [MaaControllerHandle]


class AdbController(Controller):
    """Adb 控制器 / Adb controller

    截图方式和输入方式会在启动时进行测速, 选择最快的方案
    Screenshot and input methods will be speed tested at startup, selecting the fastest option
    """

    AGENT_BINARY_PATH = os.path.join(
        os.path.dirname(__file__),
        "../MaaAgentBinary",
    )

    def __init__(
        self,
        adb_path: Union[str, Path],
        address: str,
        screencap_methods: int = MaaAdbScreencapMethodEnum.Default,
        input_methods: int = MaaAdbInputMethodEnum.Default,
        config: Optional[dict[str, Any]] = None,
        agent_path: Union[str, Path] = AGENT_BINARY_PATH,
    ):
        """创建 Adb 控制器 / Create Adb controller

        Args:
            adb_path: adb 路径 / adb path
            address: 连接地址 / connection address
            screencap_methods: 所有可使用的截图方式 / all available screenshot methods
            input_methods: 所有可使用的输入方式 / all available input methods
            config: 额外配置 / extra config
            agent_path: MaaAgentBinary 路径 / MaaAgentBinary path

        Raises:
            RuntimeError: 如果创建失败
        """
        if config is None:
            config = {}
        super().__init__()
        self._set_adb_api_properties()

        self._handle = Library.framework().MaaAdbControllerCreate(
            str(adb_path).encode(),
            address.encode(),
            MaaAdbScreencapMethod(screencap_methods),
            MaaAdbInputMethod(input_methods),
            json.dumps(config, ensure_ascii=False).encode(),
            str(agent_path).encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create ADB controller.")

    def _set_adb_api_properties(self):
        Library.framework().MaaAdbControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaAdbControllerCreate.argtypes = [
            ctypes.c_char_p,
            ctypes.c_char_p,
            MaaAdbScreencapMethod,
            MaaAdbInputMethod,
            ctypes.c_char_p,
            ctypes.c_char_p,
        ]


class HarmonyOSController(Controller):
    """Minimal HarmonyOS controller using an integrator-supplied HDC executable.

    An empty serial requires exactly one discovered device. Independent touch
    down/move/up and key down/up are unsupported and fail explicitly.
    """

    def __init__(
        self,
        hdc_path: Union[str, Path],
        hdc_serial: str,
        screencap_methods: int = MaaHarmonyOSScreencapMethodEnum.Default,
        input_methods: int = MaaHarmonyOSInputMethodEnum.Default,
        config: Optional[dict[str, Any]] = None,
        agent_path: Union[str, Path] = "",
    ):
        self._handle = None
        super().__init__()
        self._set_harmonyos_api_properties()
        self._handle = Library.framework().MaaHarmonyOSControllerCreate(
            os.fsencode(os.fspath(hdc_path)),
            hdc_serial.encode(),
            MaaHarmonyOSScreencapMethod(screencap_methods),
            MaaHarmonyOSInputMethod(input_methods),
            json.dumps(config if config is not None else {}, ensure_ascii=False).encode(),
            os.fsencode(os.fspath(agent_path)),
        )
        if not self._handle:
            raise RuntimeError("Failed to create HarmonyOS controller")

    def _set_harmonyos_api_properties(self):
        api = Library.framework()
        if not hasattr(api, "MaaHarmonyOSControllerCreate"):
            raise RuntimeError("HarmonyOS controller is not available in the current build")
        api.MaaHarmonyOSControllerCreate.restype = MaaControllerHandle
        api.MaaHarmonyOSControllerCreate.argtypes = [
            ctypes.c_char_p,
            ctypes.c_char_p,
            MaaHarmonyOSScreencapMethod,
            MaaHarmonyOSInputMethod,
            ctypes.c_char_p,
            ctypes.c_char_p,
        ]


class BrowserController(Controller):
    """Control a Chromium page over CDP.

    Attach uses a local profile. Endpoint takes config["endpoint"] (HTTP or browser WebSocket).
    Both need a target_id or find_pages() and set_target() before connecting.
    Launch takes config["url"] and starts a separate browser on first use. It can also take
    executable, user_data_dir, headless and a width/height pair. Leave target_id empty.
    """

    def __init__(
        self,
        target_id: str = "",
        mode: int = MaaBrowserConnectionModeEnum.Attach,
        input_method: int = MaaBrowserInputMethodEnum.Mouse,
        config: Optional[dict[str, Any]] = None,
    ):
        super().__init__()
        if "\0" in target_id:
            raise ValueError("Invalid browser target ID")
        api = Library.framework()
        if not hasattr(api, "MaaBrowserControllerCreate"):
            raise RuntimeError("Browser controller is not available in the current build")
        api.MaaBrowserControllerCreate.restype = MaaControllerHandle
        api.MaaBrowserControllerCreate.argtypes = [
            MaaBrowserConnectionMode,
            ctypes.c_char_p,
            MaaBrowserInputMethod,
            ctypes.c_char_p,
        ]
        api.MaaBrowserControllerFindPages.restype = MaaBool
        api.MaaBrowserControllerFindPages.argtypes = [MaaControllerHandle, MaaStringBufferHandle]
        api.MaaBrowserControllerSetTarget.restype = MaaBool
        api.MaaBrowserControllerSetTarget.argtypes = [MaaControllerHandle, ctypes.c_char_p]
        self._handle = api.MaaBrowserControllerCreate(
            mode,
            target_id.encode(),
            input_method,
            json.dumps(config if config is not None else {}, ensure_ascii=False).encode(),
        )
        if not self._handle:
            raise RuntimeError("Failed to create browser controller")

    def find_pages(self) -> list[dict[str, str]]:
        """Return target_id, title and url for each web page. May launch Chrome or prompt for approval."""
        buffer = StringBuffer()
        if not Library.framework().MaaBrowserControllerFindPages(self._handle, buffer._handle):
            raise RuntimeError("Failed to list browser pages")
        return json.loads(buffer.get())

    def set_target(self, target_id: str) -> bool:
        """Select an explicit page before post_connection()."""
        if "\0" in target_id:
            return False
        return bool(Library.framework().MaaBrowserControllerSetTarget(self._handle, target_id.encode()))


class IOSController(Controller):
    """iOS controller backed by a running xdb Server.

    Pair and prepare DDI using the xdb CLI or SDK first. The framework never owns
    device credentials. config accepts server_port (XDB_PORT or 17423),
    wifi_address (empty), wifi_port (49152), shared_control (False),
    max_bitrate (omitted, bit/s), max_fps (0/unlimited receiver output), hardware_decode (False).
    """
    def __init__(self, udid: str, screencap_methods: int = MaaIOSScreencapMethodEnum.Default,
                 connection_method: int = MaaIOSConnectionMethodEnum.Auto,
                 config: Optional[dict] = None):
        super().__init__()
        self._handle = None
        if not udid or "\0" in udid:
            raise ValueError("A nonempty iOS device UDID without NUL is required")
        self._set_ios_api_properties()
        self._handle = Library.framework().MaaIOSControllerCreate(udid.encode(), screencap_methods, connection_method,
            json.dumps(config or {}).encode())
        if not self._handle:
            raise RuntimeError("Failed to create iOS controller")

    def _set_ios_api_properties(self):
        api = Library.framework()
        if not hasattr(api, "MaaIOSControllerCreate"):
            raise RuntimeError("iOS controller is not available in the current build")
        api.MaaIOSControllerCreate.restype = MaaControllerHandle
        api.MaaIOSControllerCreate.argtypes = [ctypes.c_char_p, MaaIOSScreencapMethod,
            MaaIOSConnectionMethod, ctypes.c_char_p]


class IpcController(Controller):
    """Attach to a Provider using the connection string it supplied."""

    def __init__(self, connection: str):
        super().__init__()
        if "\0" in connection:
            raise ValueError("connection contains a NUL character")
        create = Library.framework().MaaIpcControllerCreate
        create.restype = MaaControllerHandle
        create.argtypes = [ctypes.c_char_p]
        self._handle = create(connection.encode("utf-8"))
        if not self._handle:
            raise RuntimeError("Failed to create IPC controller")


class Win32Controller(Controller):
    """Win32 控制器 / Win32 controller"""

    def __init__(
        self,
        hWnd: Union[ctypes.c_void_p, int, None],
        screencap_method: int = MaaWin32ScreencapMethodEnum.Background,
        mouse_method: int = MaaWin32InputMethodEnum.Seize,
        keyboard_method: int = MaaWin32InputMethodEnum.Seize,
    ):
        """创建 Win32 控制器 / Create Win32 controller

        Args:
            hWnd: 窗口句柄 / window handle
            screencap_method: 使用的截图方式 / screenshot method used
            mouse_method: 使用的鼠标输入方式 / mouse input method used
            keyboard_method: 使用的键盘输入方式 / keyboard input method used

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_win32_api_properties()

        self._handle = Library.framework().MaaWin32ControllerCreate(
            hWnd,
            MaaWin32ScreencapMethod(screencap_method),
            MaaWin32InputMethod(mouse_method),
            MaaWin32InputMethod(keyboard_method),
        )

        if not self._handle:
            raise RuntimeError("Failed to create Win32 controller.")

    def _set_win32_api_properties(self):
        Library.framework().MaaWin32ControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaWin32ControllerCreate.argtypes = [
            ctypes.c_void_p,
            MaaWin32ScreencapMethod,
            MaaWin32InputMethod,
            MaaWin32InputMethod,
        ]


class MacOSController(Controller):
    """MacOS 控制器 / MacOS controller"""

    def __init__(
        self,
        window_id: int,
        screencap_method: int = MaaMacOSScreencapMethodEnum.ScreenCaptureKit,
        input_method: int = MaaMacOSInputMethodEnum.GlobalEvent,
    ):
        """创建 MacOS 控制器 / Create MacOS controller

        Args:
            window_id: 窗口 ID / window ID
            screencap_method: 使用的截图方式 / screenshot method used
            input_method: 使用的输入方式 / input method used

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_macos_api_properties()

        self._handle = Library.framework().MaaMacOSControllerCreate(
            window_id,
            MaaMacOSScreencapMethod(screencap_method),
            MaaMacOSInputMethod(input_method),
        )

        if not self._handle:
            raise RuntimeError("Failed to create MacOS controller.")

    def _set_macos_api_properties(self):
        Library.framework().MaaMacOSControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaMacOSControllerCreate.argtypes = [
            ctypes.c_uint32,
            MaaMacOSScreencapMethod,
            MaaMacOSInputMethod,
        ]


class AndroidNativeController(Controller):
    """Android Native 控制器 / Android native controller

    支持多指触控：contact 为手指编号（0 为第一根手指，取值 0–15）。
    Multi-touch is supported: contact is the finger id (0 for the first finger, range 0–15).
    """

    def __init__(
        self,
        config: dict[str, Any],
    ):
        """创建 Android Native 控制器 / Create Android native controller

        Args:
            config: 控制器配置 JSON 对象 / controller config JSON object

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        create = self._set_android_native_api_properties()

        self._handle = create(
            json.dumps(config, ensure_ascii=False).encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create Android native controller.")

    def _set_android_native_api_properties(self):
        try:
            create = Library.framework().MaaAndroidNativeControllerCreate
        except AttributeError as exc:
            raise RuntimeError(
                "Android native controller is not available in this MaaFramework build.",
            ) from exc

        create.restype = MaaControllerHandle
        create.argtypes = [
            ctypes.c_char_p,
        ]
        return create


class PlayCoverController(Controller):
    """PlayCover 控制器 / PlayCover controller

    用于在 macOS 上控制通过 PlayCover 运行的 iOS 应用
    For controlling iOS apps running via PlayCover on macOS
    """

    def __init__(
        self,
        address: str,
        uuid: str,
    ):
        """创建 PlayCover 控制器 / Create PlayCover controller

        Args:
            address: PlayTools 服务地址 (host:port) / PlayTools service endpoint (host:port)
            uuid: 目标应用 bundle identifier / Target app bundle identifier

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_playcover_api_properties()

        self._handle = Library.framework().MaaPlayCoverControllerCreate(
            address.encode(),
            uuid.encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create PlayCover controller.")

    def _set_playcover_api_properties(self):
        Library.framework().MaaPlayCoverControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaPlayCoverControllerCreate.argtypes = [
            ctypes.c_char_p,
            ctypes.c_char_p,
        ]


class WlRootsController(Controller):
    """WlRoots 控制器 / WlRoots controller

    用于在 Linux 上控制在 wlroots 合成器中运行的应用
    For controlling apps running in wlroots compositor on Linux
    """

    def __init__(
        self,
        wlr_socket_path: str,
        use_win32_vk_code: bool = False,
    ):
        """创建 WlRoots 控制器 / Create WlRoots controller

        . deprecated::
            Use LinuxController instead.

        Args:
            wlr_socket_path: Wayland Socket 路径 / Wayland Socket Path
            use_win32_vk_code: 为 True 时按键被视为 Win32 VK 键码并转换为 Linux evdev 码；
                默认 False，按原始 evdev 码处理
                / When True, key codes are interpreted as Win32 Virtual-Key codes and translated
                to Linux evdev codes internally; default False passes raw evdev codes through

        Raises:
            RuntimeError: 如果创建失败
        """
        warnings.warn(
            "WlRootsController is deprecated, use LinuxController instead.",
            DeprecationWarning,
            stacklevel=2,
        )
        super().__init__()
        self._set_wlroots_api_properties()

        self._handle = Library.framework().MaaWlRootsControllerCreate(
            wlr_socket_path.encode(),
            MaaBool(use_win32_vk_code),
        )

        if not self._handle:
            raise RuntimeError("Failed to create WlRoots controller.")

    def _set_wlroots_api_properties(self):
        Library.framework().MaaWlRootsControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaWlRootsControllerCreate.argtypes = [
            ctypes.c_char_p,
            MaaBool,
        ]


class KWinController(Controller):
    """KWin 控制器 (Linux Wayland) / KWin controller (Linux Wayland)

    通过 PipeWire / xdg-desktop-portal 截图，通过 /dev/uinput 模拟输入。
    Screencap via PipeWire / xdg-desktop-portal, input via /dev/uinput.
    """

    def __init__(
        self,
        device_node: str,
        screen_width: int,
        screen_height: int,
        use_win32_vk_code: bool = False,
    ):
        """创建 KWin 控制器 / Create KWin controller

        . deprecated::
            Use LinuxController instead.

        Args:
            device_node: uinput 设备节点路径 (如 "/dev/uinput") / uinput device node path
            screen_width: 屏幕宽度（像素） / Screen width in pixels
            screen_height: 屏幕高度（像素） / Screen height in pixels
            use_win32_vk_code: 为 True 时按键被视为 Win32 VK 键码并转换为 Linux evdev 码；
                默认 False，按原始 evdev 码处理
                / When True, key codes are interpreted as Win32 Virtual-Key codes and translated
                to Linux evdev codes internally; default False passes raw evdev codes through

        Raises:
            RuntimeError: 如果创建失败
        """
        warnings.warn(
            "KWinController is deprecated, use LinuxController instead.",
            DeprecationWarning,
            stacklevel=2,
        )
        super().__init__()
        self._set_kwin_api_properties()

        if not hasattr(Library.framework(), "MaaKWinControllerCreate"):
            raise RuntimeError(
                "MaaKWinControllerCreate API is not available in the current build."
            )

        self._handle = Library.framework().MaaKWinControllerCreate(
            os.fsencode(os.fspath(device_node)),
            screen_width,
            screen_height,
            MaaBool(use_win32_vk_code),
        )

        if not self._handle:
            raise RuntimeError("Failed to create KWin controller.")

    def _set_kwin_api_properties(self):
        Library.framework().MaaKWinControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaKWinControllerCreate.argtypes = [
            ctypes.c_char_p,
            ctypes.c_int32,
            ctypes.c_int32,
            MaaBool,
        ]


class LinuxController(Controller):
    """Linux 控制器 / Linux controller

    通过 JSON 配置截图方式和输入方式，支持多种 Linux 显示服务器 (Wayland/X11) 和控制方式。
    Configurable screencap and input methods via JSON for various Linux display servers.

    窗口捕获 (gamescope 等): screencap_method 为 PipeWire 时设置 pw_node_id 直连会话 daemon 节点
    (节点可用 MaaToolkitGamescopeInstanceFindAll 发现); 输入方式 Libei 需提供 eis_socket_path
    (如 /run/user/1000/gamescope-0-ei)。
    Window capture (gamescope etc.): with PipeWire screencap, set pw_node_id to attach to a
    session-daemon node directly (discover nodes with MaaToolkitGamescopeInstanceFindAll); use
    input_method Libei with eis_socket_path for libei (EIS) input.
    """

    def __init__(
        self,
        config: dict[str, Any],
    ):
        """创建 Linux 控制器 / Create Linux controller

        Args:
            config: 控制器配置 JSON 对象，包含 screencap_method、input_method 等字段
                    Controller config JSON object, containing screencap_method, input_method, etc.
                    gamescope 节点直连示例 / gamescope node example:
                    {"screencap_method": 4, "input_method": 4, "pw_node_id": 70,
                     "eis_socket_path": "/run/user/1000/gamescope-0-ei"}

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_linux_api_properties()

        self._handle = Library.framework().MaaLinuxControllerCreate(
            json.dumps(config, ensure_ascii=False).encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create Linux controller.")

    def _set_linux_api_properties(self):
        Library.framework().MaaLinuxControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaLinuxControllerCreate.argtypes = [
            ctypes.c_char_p,
        ]


class DbgController(Controller):
    """调试控制器，轮播图片截图，基本输入操作直接返回成功

    Debug controller that cycles through images from a directory"""

    def __init__(
        self,
        read_path: Union[str, Path],
    ):
        """创建调试控制器 / Create debug controller

        Args:
            read_path: 图片目录（或单个图片文件）路径。连接时加载所有图片，截图时轮播。

                        Path to a directory of images (or a single image file). Images are loaded on
                        connect and cycled on screencap.

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_dbg_api_properties()

        self._handle = Library.framework().MaaDbgControllerCreate(
            str(read_path).encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create dbg controller.")

    def _set_dbg_api_properties(self):
        Library.framework().MaaDbgControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaDbgControllerCreate.argtypes = [
            ctypes.c_char_p,
        ]


class ReplayController(Controller):
    """回放控制器，用于回放录制文件 / Replay controller for replaying recorded operations"""

    def __init__(
        self,
        recording_path: Union[str, Path],
    ):
        """创建回放控制器 / Create replay controller

        Args:
            recording_path: 录制 JSONL 文件路径，由 RecordController 写入。截图路径基于该文件所在目录解析。

                            Path to the recording JSONL file written by RecordController. Screenshot
                            paths are resolved relative to this file's parent directory.

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_replay_api_properties()

        self._handle = Library.framework().MaaReplayControllerCreate(
            str(recording_path).encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create replay controller.")

    def _set_replay_api_properties(self):
        Library.framework().MaaReplayControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaReplayControllerCreate.argtypes = [
            ctypes.c_char_p,
        ]


class RecordController(Controller):
    """录制控制器，包装现有控制器并记录所有操作
    Record controller that wraps an existing controller and records all operations"""

    def __init__(
        self,
        inner: Controller,
        recording_path: Union[str, Path],
    ):
        """创建录制控制器 / Create record controller

        Args:
            inner: 被包装的内部控制器 / The inner controller to wrap
            recording_path: 录制 JSONL 文件输出路径。截图会保存到同目录下的 "{stem}-Screenshot" 文件夹。

                            Path to the recording JSONL file to write. Screenshots are saved to a
                            "{stem}-Screenshot" folder in the same directory.

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._inner = inner
        self._set_record_api_properties()

        self._handle = Library.framework().MaaRecordControllerCreate(
            inner._handle,
            str(recording_path).encode(),
        )

        if not self._handle:
            raise RuntimeError("Failed to create record controller.")

    def _set_record_api_properties(self):
        Library.framework().MaaRecordControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaRecordControllerCreate.argtypes = [
            MaaControllerHandle,
            ctypes.c_char_p,
        ]


class GamepadController(Controller):
    """虚拟手柄控制器 (仅 Windows) / Virtual gamepad controller (Windows only)

    通过 ViGEm 模拟 Xbox 360 或 DualShock 4 手柄，用于控制需要手柄输入的游戏。
    Emulates Xbox 360 or DualShock 4 gamepad via ViGEm for controlling games that require gamepad
    input.

    需要安装 ViGEm Bus Driver: https://github.com/ViGEm/ViGEmBus/releases
    Requires ViGEm Bus Driver: https://github.com/ViGEm/ViGEmBus/releases

    手柄操作映射:
    - click_key/key_down/key_up: 数字按键 (使用 MaaGamepadButtonEnum)
    - touch_down/touch_move/touch_up: 摇杆和扳机 (contact 使用 MaaGamepadContactEnum)
      - contact 0: 左摇杆 (x, y: -32768~32767)
      - contact 1: 右摇杆 (x, y: -32768~32767)
      - contact 2: 左扳机 (pressure: 0~255)
      - contact 3: 右扳机 (pressure: 0~255)
    """

    def __init__(
        self,
        hWnd: Union[ctypes.c_void_p, int, None],
        gamepad_type: int = MaaGamepadTypeEnum.Xbox360,
        screencap_method: int = MaaWin32ScreencapMethodEnum.FramePool,
    ):
        """创建虚拟手柄控制器 / Create virtual gamepad controller

        Args:
            hWnd: 窗口句柄，用于截图 (可为 None，不需要截图时)
            Window handle for screencap (can be None if screencap not needed)
            gamepad_type: 手柄类型 (MaaGamepadTypeEnum.Xbox360 或 MaaGamepadTypeEnum.DualShock4)
            Gamepad type
            screencap_method: 截图方式 (当 hWnd 不为 None 时使用)
            Screencap method (used when hWnd is not None)

        Raises:
            RuntimeError: 如果创建失败
        """
        super().__init__()
        self._set_gamepad_api_properties()

        self._handle = Library.framework().MaaGamepadControllerCreate(
            hWnd,
            MaaGamepadType(gamepad_type),
            MaaWin32ScreencapMethod(screencap_method),
        )

        if not self._handle:
            raise RuntimeError("Failed to create Gamepad controller.")

    def _set_gamepad_api_properties(self):
        Library.framework().MaaGamepadControllerCreate.restype = MaaControllerHandle
        Library.framework().MaaGamepadControllerCreate.argtypes = [
            ctypes.c_void_p,
            MaaGamepadType,
            MaaWin32ScreencapMethod,
        ]


class CustomController(Controller):
    _callbacks: MaaCustomControllerCallbacks

    @staticmethod
    def from_library(library_path: Union[str, Path], config: Optional[dict[str, Any]] = None) -> Controller:
        """从原生动态库创建控制器 / Create a controller backed by a native library."""
        path = str(library_path)
        if "\0" in path:
            raise ValueError("library_path contains a NUL character")
        path_bytes = path.encode()
        config_json = json.dumps(config if config is not None else {}, ensure_ascii=False, allow_nan=False).encode()

        controller = Controller()
        create = Library.framework().MaaCustomControllerCreateFromLibrary
        create.restype = MaaControllerHandle
        create.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        controller._handle = create(path_bytes, config_json)
        if not controller._handle:
            raise RuntimeError(f"Failed to create custom controller from library: {path}")
        return controller

    def __init__(self):
        super().__init__()
        self._set_custom_api_properties()

        self._callbacks = MaaCustomControllerCallbacks(
            CustomController._c_connect_agent,
            CustomController._c_connected_agent,
            CustomController._c_request_uuid_agent,
            CustomController._c_get_features_agent,
            CustomController._c_start_app_agent,
            CustomController._c_stop_app_agent,
            CustomController._c_screencap_agent,
            CustomController._c_click_agent,
            CustomController._c_swipe_agent,
            CustomController._c_touch_down_agent,
            CustomController._c_touch_move_agent,
            CustomController._c_touch_up_agent,
            CustomController._c_click_key_agent,
            CustomController._c_input_text_agent,
            CustomController._c_key_down_agent,
            CustomController._c_key_up_agent,
            CustomController._c_scroll_agent,
            CustomController._c_relative_move_agent,
            CustomController._c_shell_agent,
            CustomController._c_inactive_agent,
            CustomController._c_get_info_agent,
        )

        self._handle = Library.framework().MaaCustomControllerCreateV2(
            self.c_handle,
            self.c_arg,
            MaaCustomControllerCallbacks.ABI_VERSION,
            ctypes.sizeof(self._callbacks),
        )

        if not self._handle:
            raise RuntimeError("Failed to create Custom controller.")

    @property
    def c_handle(self) -> Any:
        return ctypes.pointer(self._callbacks)

    @property
    def c_arg(self) -> ctypes.c_void_p:
        return ctypes.c_void_p.from_buffer(ctypes.py_object(self))

    @abstractmethod
    def connect(self) -> bool:
        raise NotImplementedError

    # Intentionally shadows Controller.connected (a @property) with a method:
    # the C callback (MaaCustomControllerCallbacks.ConnectedFunc) invokes
    # `self.connected()`, so it must be callable. `connected()` is a public
    # override point (see test/python/binding_test.py), so it cannot be renamed
    # without breaking the API. The method-overrides-property clash is inherent
    # to this design, not a defect to fix.
    def connected(self) -> bool:  # pyright: ignore[reportIncompatibleMethodOverride]
        """检查是否已连接（可选实现，默认返回 True）"""
        return True

    @abstractmethod
    def request_uuid(self) -> str:
        raise NotImplementedError

    def get_features(self) -> int:
        return (
            MaaControllerFeatureEnum.UseMouseDownAndUpInsteadOfClick
            | MaaControllerFeatureEnum.UseKeyboardDownAndUpInsteadOfClick
        )

    @abstractmethod
    def start_app(self, intent: str) -> bool:
        raise NotImplementedError

    @abstractmethod
    def stop_app(self, intent: str) -> bool:
        raise NotImplementedError

    @abstractmethod
    def screencap(self) -> numpy.ndarray:
        raise NotImplementedError

    @abstractmethod
    def click(self, x: int, y: int) -> bool:
        raise NotImplementedError

    @abstractmethod
    def swipe(self, x1: int, y1: int, x2: int, y2: int, duration: int) -> bool:
        raise NotImplementedError

    @abstractmethod
    def touch_down(
        self,
        contact: int,
        x: int,
        y: int,
        pressure: int,
    ) -> bool:
        raise NotImplementedError

    @abstractmethod
    def touch_move(
        self,
        contact: int,
        x: int,
        y: int,
        pressure: int,
    ) -> bool:
        raise NotImplementedError

    @abstractmethod
    def touch_up(self, contact: int) -> bool:
        raise NotImplementedError

    @abstractmethod
    def click_key(self, keycode: int) -> bool:
        raise NotImplementedError

    @abstractmethod
    def input_text(self, text: str) -> bool:
        raise NotImplementedError

    @abstractmethod
    def key_down(self, keycode: int) -> bool:
        raise NotImplementedError

    @abstractmethod
    def key_up(self, keycode: int) -> bool:
        raise NotImplementedError

    def scroll(self, dx: int, dy: int) -> bool:
        return False

    def relative_move(self, dx: int, dy: int) -> bool:
        return False

    def shell(self, cmd: str, timeout: int) -> Optional[str]:
        return None

    def inactive(self) -> bool:
        """设置控制器为不活跃状态（可选实现，默认返回 True）"""
        return True

    def get_custom_info(self) -> dict[str, Any]:
        """获取自定义控制器的额外信息（可选实现，默认返回空字典）

        Get custom controller's extra info (optional, returns empty dict by default)

        Returns:
            Dict[str, Any]: 额外信息，将与基础信息合并 / Extra info, will be merged with base info
        """
        return {}

    @staticmethod
    @MaaCustomControllerCallbacks.ConnectFunc
    def _c_connect_agent(
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.connect())

    @staticmethod
    @MaaCustomControllerCallbacks.ConnectedFunc
    def _c_connected_agent(
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.connected())

    @staticmethod
    @MaaCustomControllerCallbacks.RequestUuidFunc
    def _c_request_uuid_agent(
        trans_arg: ctypes.c_void_p,
        c_buffer: MaaStringBufferHandle,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        uuid = self.request_uuid()

        uuid_buffer = StringBuffer(c_buffer)
        uuid_buffer.set(uuid)
        return int(True)

    @staticmethod
    @MaaCustomControllerCallbacks.GetFeaturesFunc
    def _c_get_features_agent(trans_arg: ctypes.c_void_p) -> int:
        if not trans_arg:
            return int(MaaControllerFeatureEnum.Null)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.get_features())

    @staticmethod
    @MaaCustomControllerCallbacks.StartAppFunc
    def _c_start_app_agent(
        c_intent: bytes,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.start_app(c_intent.decode()))

    @staticmethod
    @MaaCustomControllerCallbacks.StopAppFunc
    def _c_stop_app_agent(
        c_intent: bytes,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.stop_app(c_intent.decode()))

    @staticmethod
    @MaaCustomControllerCallbacks.ScreencapFunc
    def _c_screencap_agent(
        trans_arg: ctypes.c_void_p,
        c_buffer: MaaStringBufferHandle,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        # 回调是 C 到 Python 的边界：这里逃逸的异常会被 ctypes 记为 "Exception ignored"
        # 并返回默认值，所以集中转成受控的截图失败，同时保留堆栈便于定位自定义实现的问题
        try:
            image = self.screencap()

            buffer = ImageBuffer(c_buffer)
            return int(buffer.set(image))
        except Exception:
            traceback.print_exc()
            return int(False)

    @staticmethod
    @MaaCustomControllerCallbacks.ClickFunc
    def _c_click_agent(
        c_x: ctypes.c_int32,
        c_y: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.click(int(c_x), int(c_y)))

    @staticmethod
    @MaaCustomControllerCallbacks.SwipeFunc
    def _c_swipe_agent(
        c_x1: ctypes.c_int32,
        c_y1: ctypes.c_int32,
        c_x2: ctypes.c_int32,
        c_y2: ctypes.c_int32,
        c_duration: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.swipe(int(c_x1), int(c_y1), int(c_x2), int(c_y2), int(c_duration)))

    @staticmethod
    @MaaCustomControllerCallbacks.TouchDownFunc
    def _c_touch_down_agent(
        c_contact: ctypes.c_int32,
        c_x: ctypes.c_int32,
        c_y: ctypes.c_int32,
        c_pressure: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.touch_down(int(c_contact), int(c_x), int(c_y), int(c_pressure)))

    @staticmethod
    @MaaCustomControllerCallbacks.TouchMoveFunc
    def _c_touch_move_agent(
        c_contact: ctypes.c_int32,
        c_x: ctypes.c_int32,
        c_y: ctypes.c_int32,
        c_pressure: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.touch_move(int(c_contact), int(c_x), int(c_y), int(c_pressure)))

    @staticmethod
    @MaaCustomControllerCallbacks.TouchUpFunc
    def _c_touch_up_agent(
        c_contact: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.touch_up(int(c_contact)))

    @staticmethod
    @MaaCustomControllerCallbacks.ClickKeyFunc
    def _c_click_key_agent(
        c_keycode: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.click_key(int(c_keycode)))

    @staticmethod
    @MaaCustomControllerCallbacks.KeyDownFunc
    def _c_key_down_agent(
        c_keycode: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.key_down(int(c_keycode)))

    @staticmethod
    @MaaCustomControllerCallbacks.KeyUpFunc
    def _c_key_up_agent(
        c_keycode: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.key_up(int(c_keycode)))

    @staticmethod
    @MaaCustomControllerCallbacks.InputTextFunc
    def _c_input_text_agent(
        c_text: bytes,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.input_text(c_text.decode()))

    @staticmethod
    @MaaCustomControllerCallbacks.ScrollFunc
    def _c_scroll_agent(
        c_dx: ctypes.c_int32,
        c_dy: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.scroll(int(c_dx), int(c_dy)))

    @staticmethod
    @MaaCustomControllerCallbacks.RelativeMoveFunc
    def _c_relative_move_agent(
        c_dx: ctypes.c_int32,
        c_dy: ctypes.c_int32,
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.relative_move(int(c_dx), int(c_dy)))

    @staticmethod
    @MaaCustomControllerCallbacks.ShellFunc
    def _c_shell_agent(
        c_cmd: bytes,
        c_timeout: ctypes.c_int64,
        trans_arg: ctypes.c_void_p,
        c_buffer: MaaStringBufferHandle,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        result = self.shell(c_cmd.decode(), int(c_timeout))
        if result is None:
            return int(False)

        output_buffer = StringBuffer(c_buffer)
        output_buffer.set(result)
        return int(True)

    @staticmethod
    @MaaCustomControllerCallbacks.InactiveFunc
    def _c_inactive_agent(
        trans_arg: ctypes.c_void_p,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        return int(self.inactive())

    @staticmethod
    @MaaCustomControllerCallbacks.GetInfoFunc
    def _c_get_info_agent(
        trans_arg: ctypes.c_void_p,
        c_buffer: MaaStringBufferHandle,
    ) -> int:
        if not trans_arg:
            return int(False)

        self: CustomController = ctypes.cast(
            trans_arg,
            ctypes.py_object,
        ).value

        info = self.get_custom_info()

        info_buffer = StringBuffer(c_buffer)
        info_buffer.set(json.dumps(info, ensure_ascii=False))
        return int(True)

    def _set_custom_api_properties(self):
        Library.framework().MaaCustomControllerCreateV2.restype = MaaControllerHandle
        Library.framework().MaaCustomControllerCreateV2.argtypes = [
            ctypes.POINTER(MaaCustomControllerCallbacks),
            ctypes.c_void_p,
            ctypes.c_uint32,
            ctypes.c_uint64,
        ]


class ControllerEventSink(EventSink):
    @dataclass
    class ControllerActionDetail:
        ctrl_id: int
        uuid: str
        action: str
        param: dict[str, Any]
        info: dict[str, Any]

    def on_controller_action(
        self,
        controller: Controller,
        noti_type: NotificationType,
        detail: ControllerActionDetail,
    ):
        pass

    def on_raw_notification(self, controller: Controller, msg: str, details: dict[str, Any]) -> None:
        pass

    def _on_raw_notification(self, handle: ctypes.c_void_p, msg: str, details: dict[str, Any]) -> None:
        controller = Controller(handle=handle)
        self.on_raw_notification(controller, msg, details)

        noti_type = EventSink._notification_type(msg)
        if msg.startswith("Controller.Action"):
            detail = self.ControllerActionDetail(
                ctrl_id=details["ctrl_id"],
                uuid=details["uuid"],
                action=details["action"],
                param=details["param"],
                info=details["info"],
            )
            self.on_controller_action(controller, noti_type, detail)

        else:
            self.on_unknown_notification(controller, msg, details)
