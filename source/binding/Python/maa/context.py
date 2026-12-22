import ctypes
import dataclasses
import json
from dataclasses import dataclass
from typing import Any, Optional

import numpy

from .buffer import ImageBuffer, RectBuffer, StringBuffer, StringListBuffer
from .define import *
from .event_sink import EventSink, NotificationType
from .job import TaskJob
from .library import Library
from .pipeline import (
    JActionParam,
    JActionType,
    JNodeAttr,
    JPipelineData,
    JPipelineParser,
    JRecognitionParam,
    JRecognitionType,
    JWaitFreezes,
)
from .tasker import Tasker


class Context:
    _handle: MaaContextHandle
    _tasker: Tasker

    ### public ###

    def __init__(self, handle: MaaContextHandle):
        self._set_api_properties()

        self._handle = handle
        if not self._handle:
            raise ValueError("handle is None")

        self._init_tasker()

    def __del__(self):
        pass

    def run_task(self, entry: str, pipeline_override: Optional[dict[str, Any]] = None) -> Optional[TaskDetail]:
        """同步执行任务 / Synchronously execute task

        Args:
            entry: 任务入口 / Task entry
            pipeline_override: 用于覆盖的 json / JSON for overriding

        Returns:
            Optional[TaskDetail]: 任务详情，执行失败则返回 None / Task detail, or None if execution failed
        """
        if pipeline_override is None:
            pipeline_override = {}
        task_id = int(
            Library.framework().MaaContextRunTask(self._handle, *Context._gen_post_param(entry, pipeline_override))
        )
        if not task_id:
            return None

        return self.tasker.get_task_detail(task_id)

    def run_recognition(
        self,
        entry: str,
        image: numpy.ndarray,
        pipeline_override: Optional[dict[str, Any]] = None,
    ) -> Optional[RecognitionDetail]:
        """同步执行识别逻辑 / Synchronously execute recognition logic

        不会执行后续操作, 不会执行后续 next
        Will not execute subsequent operations or next steps

        Args:
            entry: 任务名 / Task name
            image: 前序截图 / Previous screenshot
            pipeline_override: 用于覆盖的 json / JSON for overriding

        Returns:
            Optional[RecognitionDetail]: 识别结果。无论是否命中，只要尝试进行了识别，就会返回；
            请通过 RecognitionDetail.hit 判断是否命中。只在未能启动识别流程时（如 entry 不存在、node disabled、image
            为空等），才可能返回
            None。
            Recognition detail. It always returns as long as recognition was attempted;
            use RecognitionDetail.hit to determine hit. Only return None if the recognition process
            fails to start
            (e.g., entry does not exist, node is disabled, image is empty).
        """
        if pipeline_override is None:
            pipeline_override = {}
        image_buffer = ImageBuffer()
        image_buffer.set(image)
        reco_id = int(
            Library.framework().MaaContextRunRecognition(
                self._handle,
                *Context._gen_post_param(entry, pipeline_override),
                image_buffer._handle,
            )
        )
        if not reco_id:
            return None

        return self.tasker.get_recognition_detail(reco_id)

    def run_action(
        self,
        entry: str,
        box: RectType = (0, 0, 0, 0),
        reco_detail: str = "",
        pipeline_override: Optional[dict[str, Any]] = None,
    ) -> Optional[ActionDetail]:
        """同步执行操作逻辑 / Synchronously execute action logic

        不会执行后续 next
        Will not execute subsequent next steps

        Args:
            entry: 任务名 / Task name
            box: 前序识别位置 / Previous recognition position
            reco_detail: 前序识别详情 / Previous recognition details
            pipeline_override: 用于覆盖的 json / JSON for overriding

        Returns:
            Optional[ActionDetail]: 操作结果。无论动作是否成功，只要尝试执行了动作，就会返回；
            请通过 ActionDetail.success 判断是否执行成功。只在未能启动动作流程时（如 entry 不存在、node disabled
            等），才可能返回 None。
            Action detail. It always returns as long as the action was attempted;
            use ActionDetail.success to determine success. Only return None if the action flow fails
            to start
            (e.g., entry does not exist, node is disabled, etc.).
        """
        if pipeline_override is None:
            pipeline_override = {}
        rect = RectBuffer()
        rect.set(box)

        act_id = int(
            Library.framework().MaaContextRunAction(
                self._handle,
                *Context._gen_post_param(entry, pipeline_override),
                rect._handle,
                reco_detail.encode(),
            )
        )

        if not act_id:
            return None

        return self.tasker.get_action_detail(act_id)

    def run_recognition_direct(
        self,
        reco_type: JRecognitionType,
        reco_param: JRecognitionParam,
        image: numpy.ndarray,
    ) -> Optional[RecognitionDetail]:
        """同步执行识别 / Synchronously execute recognition

        直接使用识别类型和参数执行，无需通过 pipeline entry。
        Execute directly with recognition type and parameters, without requiring a pipeline entry.

        Args:
            reco_type: 识别类型 / Recognition type
            reco_param: 识别参数 / Recognition parameters
            image: 前序截图 / Previous screenshot

        Returns:
            Optional[RecognitionDetail]: 识别结果。无论是否命中，只要尝试进行了识别，就会返回；
            请通过 RecognitionDetail.hit 判断是否命中。只在未能启动识别流程时才可能返回 None。
            Recognition detail. It always returns as long as recognition was attempted;
            use RecognitionDetail.hit to determine hit. Only return None if the recognition process
            fails to start.
        """
        img_buffer = ImageBuffer()
        img_buffer.set(image)
        reco_param_json = json.dumps(dataclasses.asdict(reco_param), ensure_ascii=False)
        reco_id = int(
            Library.framework().MaaContextRunRecognitionDirect(
                self._handle,
                reco_type.encode(),
                reco_param_json.encode(),
                img_buffer._handle,
            )
        )
        if not reco_id:
            return None

        return self.tasker.get_recognition_detail(reco_id)

    def run_action_direct(
        self,
        action_type: JActionType,
        action_param: JActionParam,
        box: RectType = (0, 0, 0, 0),
        reco_detail: str = "",
    ) -> Optional[ActionDetail]:
        """同步执行操作 / Synchronously execute action

        直接使用操作类型和参数执行，无需通过 pipeline entry。
        Execute directly with action type and parameters, without requiring a pipeline entry.

        Args:
            action_type: 操作类型 / Action type
            action_param: 操作参数 / Action parameters
            box: 前序识别位置 / Previous recognition position
            reco_detail: 前序识别详情 / Previous recognition details

        Returns:
            Optional[ActionDetail]: 操作结果。无论动作是否成功，只要尝试执行了动作，就会返回；
            请通过 ActionDetail.success 判断是否执行成功。只在未能启动动作流程时才可能返回 None。
            Action detail. It always returns as long as the action was attempted;
            use ActionDetail.success to determine success. Only return None if the action flow fails
            to start.
        """
        rect_buffer = RectBuffer()
        rect_buffer.set(box)
        action_param_json = json.dumps(dataclasses.asdict(action_param), ensure_ascii=False)
        act_id = int(
            Library.framework().MaaContextRunActionDirect(
                self._handle,
                action_type.encode(),
                action_param_json.encode(),
                rect_buffer._handle,
                reco_detail.encode(),
            )
        )
        if not act_id:
            return None

        return self.tasker.get_action_detail(act_id)

    def override_pipeline(self, pipeline_override: dict[str, Any]) -> bool:
        """覆盖 pipeline / Override pipeline_override

        Args:
            pipeline_override: 用于覆盖的 json / JSON for overriding

        Returns:
            bool: 是否成功 / Whether successful
        """
        pipeline_json = json.dumps(pipeline_override, ensure_ascii=False)

        return bool(
            Library.framework().MaaContextOverridePipeline(
                self._handle,
                pipeline_json.encode(),
            )
        )

    def override_next(self, name: str, next_list: list[str]) -> bool:
        """覆盖任务的 next 列表 / Override the next list of task

        如果节点不存在，此方法会失败
        This method will fail if the node does not exist

        Args:
            name: 任务名 / Task name
            next_list: next 列表 / Next list

        Returns:
            bool: 成功返回 True，如果节点不存在则返回 False / Returns True on success, False if node does not exist
        """
        list_buffer = StringListBuffer()
        list_buffer.set(next_list)

        return bool(Library.framework().MaaContextOverrideNext(self._handle, name.encode(), list_buffer._handle))

    def override_image(self, image_name: str, image: numpy.ndarray) -> bool:
        """覆盖图片 / Override the image corresponding to image_name

        Args:
            image_name: 图片名 / Image name
            image: 图片数据 / Image data

        Returns:
            bool: 是否成功 / Whether successful
        """
        image_buffer = ImageBuffer()
        image_buffer.set(image)

        return bool(
            Library.framework().MaaContextOverrideImage(self._handle, image_name.encode(), image_buffer._handle)
        )

    def get_node_data(self, name: str) -> Optional[dict[str, Any]]:
        """获取任务当前的定义 / Get the current definition of task

        Args:
            name: 任务名 / Task name

        Returns:
            Optional[Dict]: 任务定义字典，如果不存在则返回 None / Task definition dict, or None if not exists
        """
        string_buffer = StringBuffer()
        if not Library.framework().MaaContextGetNodeData(self._handle, name.encode(), string_buffer._handle):
            return None

        data = string_buffer.get()
        if not data:
            return None

        try:
            return json.loads(data)
        except json.JSONDecodeError:
            return None

    def get_node_object(self, name: str) -> Optional[JPipelineData]:
        """获取任务当前的定义（解析为对象） / Get the current definition of task (parsed as object)

        Args:
            name: 任务名 / Task name

        Returns:
            Optional[JPipelineData]: 任务定义对象，如果不存在则返回 None
            Task definition object, or None if not exists
        """
        node_data = self.get_node_data(name)

        if not node_data:
            return None

        return JPipelineParser.parse_pipeline_data(node_data)

    @property
    def tasker(self) -> Tasker:
        """获取实例 / Get instance

        Returns:
            Tasker: 实例对象 / Instance object
        """
        return self._tasker

    def get_task_job(self) -> TaskJob:
        """获取对应任务号的任务作业 / Get task job for corresponding task id

        Returns:
            TaskJob: 任务作业对象 / Task job object

        Raises:
            ValueError: 如果任务 id 为 None
        """
        task_id = Library.framework().MaaContextGetTaskId(self._handle)
        if not task_id:
            raise ValueError("task_id is None")

        return self.tasker._gen_task_job(task_id)

    def clone(self) -> "Context":
        """复制上下文 / Clone context

        Returns:
            Context: 复制的上下文对象 / Cloned context object

        Raises:
            ValueError: 如果克隆失败
        """
        cloned_handle = Library.framework().MaaContextClone(self._handle)
        if not cloned_handle:
            raise ValueError("cloned_handle is None")

        return Context(cloned_handle)

    def set_anchor(self, anchor_name: str, node_name: str) -> bool:
        """设置锚点 / Set anchor

        Args:
            anchor_name: 锚点名称 / Anchor name
            node_name: 节点名称 / Node name

        Returns:
            bool: 是否成功 / Whether successful
        """
        return bool(Library.framework().MaaContextSetAnchor(self._handle, anchor_name.encode(), node_name.encode()))

    def get_anchor(self, anchor_name: str) -> Optional[str]:
        """获取锚点对应的节点名 / Get node name for anchor

        Args:
            anchor_name: 锚点名称 / Anchor name

        Returns:
            Optional[str]: 节点名称，如果不存在则返回 None / Node name, or None if not exists
        """
        string_buffer = StringBuffer()
        if not Library.framework().MaaContextGetAnchor(self._handle, anchor_name.encode(), string_buffer._handle):
            return None

        return string_buffer.get()

    def get_hit_count(self, node_name: str) -> int:
        """获取节点命中计数 / Get hit count for node

        Args:
            node_name: 节点名称 / Node name

        Returns:
            int: 命中计数 / Hit count
        """
        count = ctypes.c_uint64()
        if not Library.framework().MaaContextGetHitCount(self._handle, node_name.encode(), ctypes.byref(count)):
            return 0
        return count.value

    def clear_hit_count(self, node_name: str) -> bool:
        """清除节点命中计数 / Clear hit count for node

        Args:
            node_name: 节点名称 / Node name

        Returns:
            bool: 是否成功 / Whether successful
        """
        return bool(Library.framework().MaaContextClearHitCount(self._handle, node_name.encode()))

    def wait_freezes(
        self,
        time: int = 0,
        box: Optional[tuple[int, int, int, int]] = None,
        wait_freezes_param: Optional[JWaitFreezes] = None,
    ) -> bool:
        """等待画面静止 / Wait for screen to stabilize (freeze)

        Args:
            time: 等待时间（毫秒） / Wait time in milliseconds
            box: 识别命中的区域 (x, y, w, h)，用于 target 为 Self 时计算 ROI
            Recognition hit box, used when target is Self to calculate ROI
            wait_freezes_param: 等待参数，使用 JWaitFreezes。支持 time, target, target_offset, threshold,
            method, rate_limit, timeout

                              Wait parameters, use JWaitFreezes. Supports time, target,
                              target_offset, threshold, method, rate_limit, timeout

        Returns:
            bool: 是否成功 / Whether successful

        Note:
            - time 和 wait_freezes_param.time 互斥，不能同时为非零或同时为零
            time and wait_freezes_param.time are mutually exclusive
            - target 的内置默认值为 True（Self），使用 box；默认参数下省略 box 会返回 False
            The built-in default target is True (Self) and uses box; omitting box with default parameters returns False
            - 全屏等待请显式设置 target=[0, 0, 0, 0]，按当前截图尺寸解析
            For a full-screen wait, explicitly set target=[0, 0, 0, 0], resolved using the current screenshot size
        """
        rect_buffer = None
        if box:
            rect_buffer = RectBuffer()
            rect_buffer.set(box)

        # Convert JWaitFreezes to dict
        from dataclasses import asdict

        param_dict = asdict(wait_freezes_param) if wait_freezes_param is not None else {}
        param_json = json.dumps(param_dict, ensure_ascii=False)

        return bool(
            Library.framework().MaaContextWaitFreezes(
                self._handle,
                ctypes.c_uint64(time),
                rect_buffer._handle if rect_buffer else None,
                param_json.encode(),
            )
        )

    ### private ###

    def _init_tasker(self):
        tasker_handle = Library.framework().MaaContextGetTasker(self._handle)
        if not tasker_handle:
            raise ValueError("tasker_handle is None")
        self._tasker = Tasker(handle=tasker_handle)

    @staticmethod
    def _gen_post_param(entry: str, pipeline_override: dict[str, Any]) -> tuple[bytes, bytes]:
        pipeline_json = json.dumps(pipeline_override, ensure_ascii=False)

        return (
            entry.encode(),
            pipeline_json.encode(),
        )

    _api_properties_initialized: bool = False

    @staticmethod
    def _set_api_properties():
        if Context._api_properties_initialized:
            return

        with Library._api_lock:
            if Context._api_properties_initialized:
                return

            Context._assign_api_properties()
            Context._api_properties_initialized = True

    @staticmethod
    def _assign_api_properties() -> None:
        Library.framework().MaaContextRunTask.restype = MaaTaskId
        Library.framework().MaaContextRunTask.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.c_char_p,
        ]

        Library.framework().MaaContextRunRecognition.restype = MaaRecoId
        Library.framework().MaaContextRunRecognition.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            MaaImageBufferHandle,
        ]

        Library.framework().MaaContextRunAction.restype = MaaActId
        Library.framework().MaaContextRunAction.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            MaaRectHandle,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaContextRunRecognitionDirect.restype = MaaRecoId
        Library.framework().MaaContextRunRecognitionDirect.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            MaaImageBufferHandle,
        ]

        Library.framework().MaaContextRunActionDirect.restype = MaaActId
        Library.framework().MaaContextRunActionDirect.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.c_char_p,
            MaaRectHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaContextOverridePipeline.restype = MaaBool
        Library.framework().MaaContextOverridePipeline.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaContextOverrideNext.restype = MaaBool
        Library.framework().MaaContextOverrideNext.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            MaaStringListBufferHandle,
        ]

        Library.framework().MaaContextOverrideImage.restype = MaaBool
        Library.framework().MaaContextOverrideImage.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            MaaImageBufferHandle,
        ]

        Library.framework().MaaContextGetNodeData.restype = MaaBool
        Library.framework().MaaContextGetNodeData.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaContextGetTaskId.restype = MaaTaskId
        Library.framework().MaaContextGetTaskId.argtypes = [
            MaaContextHandle,
        ]

        Library.framework().MaaContextGetTasker.restype = MaaTaskerHandle
        Library.framework().MaaContextGetTasker.argtypes = [
            MaaContextHandle,
        ]

        Library.framework().MaaContextClone.restype = MaaContextHandle
        Library.framework().MaaContextClone.argtypes = [
            MaaContextHandle,
        ]

        Library.framework().MaaContextSetAnchor.restype = MaaBool
        Library.framework().MaaContextSetAnchor.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.c_char_p,
        ]

        Library.framework().MaaContextGetAnchor.restype = MaaBool
        Library.framework().MaaContextGetAnchor.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaContextGetHitCount.restype = MaaBool
        Library.framework().MaaContextGetHitCount.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            ctypes.POINTER(ctypes.c_uint64),
        ]

        Library.framework().MaaContextClearHitCount.restype = MaaBool
        Library.framework().MaaContextClearHitCount.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaContextWaitFreezes.restype = MaaBool
        Library.framework().MaaContextWaitFreezes.argtypes = [
            MaaContextHandle,
            ctypes.c_uint64,
            MaaRectHandle,
            ctypes.c_char_p,
        ]


class ContextEventSink(EventSink):
    @dataclass
    class ContextTaskDetail:
        task_id: int
        entry: str
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_context_task(self, context: Context, noti_type: NotificationType, detail: ContextTaskDetail):
        pass

    def on_node_transition(self, context: Context, details: dict[str, Any]):
        pass

    @dataclass
    class NodeWaitFreezesDetail:
        task_id: int
        wf_id: int
        name: str
        phase: str
        roi: tuple[int, int, int, int]
        param: dict[str, Any]
        reco_ids: list[int]
        elapsed: Optional[int]
        focus: Any
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_wait_freezes(
        self,
        context: Context,
        noti_type: NotificationType,
        detail: NodeWaitFreezesDetail,
    ):
        pass

    @dataclass
    class NodeNextListDetail:
        task_id: int
        name: str
        next_list: list[JNodeAttr]
        focus: Any
        list_id: Optional[int] = None
        node_id: Optional[int] = None
        list_type: Optional[str] = None
        round: Optional[int] = None
        selected_index: Optional[int] = None
        reco_id: Optional[int] = None
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_next_list(
        self,
        context: Context,
        noti_type: NotificationType,
        detail: NodeNextListDetail,
    ):
        pass

    @dataclass
    class NodeRecognitionDetail:
        task_id: int
        reco_id: int
        name: str
        focus: Any
        anchor: Optional[str] = None
        pipeline: Optional[dict[str, Any]] = None
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_recognition(
        self,
        context: Context,
        noti_type: NotificationType,
        detail: NodeRecognitionDetail,
    ):
        pass

    @dataclass
    class NodeActionDetail:
        task_id: int
        action_id: int
        name: str
        focus: Any
        pipeline: Optional[dict[str, Any]] = None
        reco_id: Optional[int] = None
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_action(self, context: Context, noti_type: NotificationType, detail: NodeActionDetail):
        pass

    @dataclass
    class NodePipelineNodeDetail:
        task_id: int
        node_id: int
        name: str
        focus: Any
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_pipeline_node(
        self,
        context: Context,
        noti_type: NotificationType,
        detail: NodePipelineNodeDetail,
    ):
        pass

    @dataclass
    class NodeRecognitionNodeDetail:
        task_id: int
        node_id: int
        name: str
        focus: Any
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_recognition_node(
        self,
        context: Context,
        noti_type: NotificationType,
        detail: NodeRecognitionNodeDetail,
    ):
        pass

    @dataclass
    class NodeActionNodeDetail:
        task_id: int
        node_id: int
        name: str
        focus: Any
        context_id: Optional[int] = None
        parent_task_id: Optional[int] = None
        task_parent: Optional[dict[str, Any]] = None
        parent: Optional[dict[str, Any]] = None
        reason: Optional[str] = None

    def on_node_action_node(
        self,
        context: Context,
        noti_type: NotificationType,
        detail: NodeActionNodeDetail,
    ):
        pass

    def on_raw_notification(self, context: Context, msg: str, details: dict[str, Any]) -> None:
        pass

    def _on_raw_notification(self, handle: ctypes.c_void_p, msg: str, details: dict[str, Any]) -> None:
        context = Context(handle=handle)
        self.on_raw_notification(context, msg, details)

        runtime = {key: details.get(key) for key in ("context_id", "parent_task_id", "task_parent", "parent", "reason")}
        noti_type = EventSink._notification_type(msg)
        if msg.startswith("Node.WaitFreezes"):
            detail = self.NodeWaitFreezesDetail(
                **runtime,
                task_id=details["task_id"],
                wf_id=details["wf_id"],
                name=details["name"],
                phase=details["phase"],
                roi=tuple(details["roi"]),
                param=details["param"],
                reco_ids=details.get("reco_ids", []),
                elapsed=details.get("elapsed"),
                focus=details["focus"],
            )
            self.on_node_wait_freezes(context, noti_type, detail)

        elif msg.startswith("Node.NextList"):
            next_list = JPipelineParser._parse_node_attr_list(details["list"])
            detail = self.NodeNextListDetail(
                **runtime,
                task_id=details["task_id"],
                name=details["name"],
                next_list=next_list,
                list_id=details.get("list_id"),
                node_id=details.get("node_id"),
                list_type=details.get("list_type"),
                round=details.get("round"),
                selected_index=details.get("selected_index"),
                reco_id=details.get("reco_id"),
                focus=details["focus"],
            )
            self.on_node_next_list(context, noti_type, detail)

        elif msg.startswith("Node.PipelineNode"):
            detail = self.NodePipelineNodeDetail(
                **runtime,
                task_id=details["task_id"],
                node_id=details["node_id"],
                name=details["name"],
                focus=details["focus"],
            )
            self.on_node_pipeline_node(context, noti_type, detail)

        elif msg.startswith("Node.RecognitionNode"):
            detail = self.NodeRecognitionNodeDetail(
                **runtime,
                task_id=details["task_id"],
                node_id=details["node_id"],
                name=details["name"],
                focus=details["focus"],
            )
            self.on_node_recognition_node(context, noti_type, detail)

        elif msg.startswith("Node.ActionNode"):
            detail = self.NodeActionNodeDetail(
                **runtime,
                task_id=details["task_id"],
                node_id=details["node_id"],
                name=details["name"],
                focus=details["focus"],
            )
            self.on_node_action_node(context, noti_type, detail)

        elif msg.startswith("Node.Recognition"):
            detail = self.NodeRecognitionDetail(
                **runtime,
                task_id=details["task_id"],
                reco_id=details["reco_id"],
                name=details["name"],
                focus=details["focus"],
                anchor=details.get("anchor"),
                pipeline=details.get("pipeline"),
            )
            self.on_node_recognition(context, noti_type, detail)

        elif msg.startswith("Node.Action"):
            detail = self.NodeActionDetail(
                reco_id=details.get("reco_id"),
                **runtime,
                task_id=details["task_id"],
                action_id=details["action_id"],
                name=details["name"],
                focus=details["focus"],
                pipeline=details.get("pipeline"),
            )
            self.on_node_action(context, noti_type, detail)

        elif msg.startswith("Context.Task."):
            self.on_context_task(context, noti_type, self.ContextTaskDetail(
                task_id=details["task_id"], entry=details["entry"], **runtime,
            ))
        elif msg == "Node.Transition":
            self.on_node_transition(context, details)
        else:
            self.on_unknown_notification(context, msg, details)


class ResetNextHitCountsOnError(ContextEventSink):
    """在 on_error 目标动作成功后清除来源节点 next 中已命中节点的计数。
    Reset hit counts of the source node's direct next candidates after a successful on_error action.
    """

    def on_node_transition(self, context: Context, details: dict[str, Any]) -> None:
        if details["reason"] != "on_error":
            return

        # Node.Transition is also emitted when the selected action fails.
        recovery = context.tasker.get_node_detail(details["to_node_id"])
        if recovery is None or not recovery.completed:
            return

        parent = context.get_node_object(details["from"])
        if parent is None:
            return

        for candidate in parent.next:
            name = context.get_anchor(candidate.name) if candidate.anchor else candidate.name
            if name and context.get_hit_count(name) > 0:
                context.clear_hit_count(name)
