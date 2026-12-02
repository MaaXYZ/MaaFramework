import ctypes
import json
import pathlib
import warnings
from dataclasses import dataclass
from typing import TYPE_CHECKING, Any, Callable, Optional, Union

import numpy

from .buffer import ImageBuffer, StringBuffer, StringListBuffer
from .define import *
from .event_sink import EventSink, NotificationType
from .job import Job
from .library import Library
from .pipeline import (
    JActionParam,
    JActionType,
    JPipelineData,
    JPipelineParser,
    JRecognitionParam,
    JRecognitionType,
)

if TYPE_CHECKING:
    from .custom_action import CustomAction
    from .custom_recognition import CustomRecognition


class Resource:
    _handle: MaaResourceHandle
    _own: bool

    ### public ###

    def __init__(
        self,
        handle: Optional[MaaResourceHandle] = None,
    ):
        """创建资源 / Create resource

        Args:
            handle: 可选的外部句柄 / Optional external handle

        Raises:
            RuntimeError: 如果创建失败
        """

        self._set_api_properties()

        if handle:
            self._handle = handle
            self._own = False
        else:
            self._handle = Library.framework().MaaResourceCreate()
            self._own = True

        if not self._handle:
            raise RuntimeError("Failed to create resource.")

        self._custom_action_holder: dict[str, CustomAction] = {}
        self._custom_recognition_holder: dict[str, CustomRecognition] = {}

    def __del__(self):
        if self._handle and self._own:
            Library.framework().MaaResourceDestroy(self._handle)

    def post_bundle(self, path: Union[pathlib.Path, str]) -> Job:
        """异步加载资源 / Asynchronously load resources from path

        这是一个异步操作，会立即返回一个 Job 对象
        This is an asynchronous operation that immediately returns a Job object

        Args:
            path: 资源路径 / Resource path

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        res_id = Library.framework().MaaResourcePostBundle(self._handle, str(path).encode())
        return Job(res_id, self._status, self._wait)

    def post_ocr_model(self, path: Union[pathlib.Path, str]) -> Job:
        """异步加载 OCR 模型 / Asynchronously load OCR model from path

        这是一个异步操作，会立即返回一个 Job 对象
        This is an asynchronous operation that immediately returns a Job object

        Args:
            path: OCR 模型目录路径 / OCR model directory path

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        res_id = Library.framework().MaaResourcePostOcrModel(self._handle, str(path).encode())
        return Job(res_id, self._status, self._wait)

    def post_pipeline(self, path: Union[pathlib.Path, str]) -> Job:
        """异步加载 Pipeline / Asynchronously load pipeline from path

        这是一个异步操作，会立即返回一个 Job 对象
        This is an asynchronous operation that immediately returns a Job object

        支持加载目录或单个 json/jsonc 文件
        Supports loading a directory or a single json/jsonc file

        Args:
            path: Pipeline 目录或文件路径 / Pipeline directory or file path

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        res_id = Library.framework().MaaResourcePostPipeline(self._handle, str(path).encode())
        return Job(res_id, self._status, self._wait)

    def post_image(self, path: Union[pathlib.Path, str]) -> Job:
        """异步加载图片资源 / Asynchronously load image resources from path

        这是一个异步操作，会立即返回一个 Job 对象
        This is an asynchronous operation that immediately returns a Job object

        支持加载目录或单个图片文件
        Supports loading a directory or a single image file

        Args:
            path: 图片目录或文件路径 / Image directory or file path

        Returns:
            Job: 作业对象，可通过 status/wait 查询状态 / Job object, can query status via status/wait
        """
        res_id = Library.framework().MaaResourcePostImage(self._handle, str(path).encode())
        return Job(res_id, self._status, self._wait)

    def override_pipeline(self, pipeline_override: dict[str, Any]) -> bool:
        """覆盖 pipeline / Override pipeline_override

        Args:
            pipeline_override: 用于覆盖的 json / JSON for overriding

        Returns:
            bool: 是否成功 / Whether successful
        """
        pipeline_json = json.dumps(pipeline_override, ensure_ascii=False)

        return bool(
            Library.framework().MaaResourceOverridePipeline(
                self._handle,
                pipeline_json.encode(),
            )
        )

    def override_next(self, name: str, next_list: list[str]) -> bool:
        """覆盖任务的 next 列表 / Override the next list of task

        注意：此方法会直接设置 next 列表，即使节点不存在也会创建
        Note: This method directly sets the next list, creating the node if it doesn't exist

        Args:
            name: 任务名 / Task name
            next_list: next 列表 / Next list

        Returns:
            bool: 总是返回 True / Always returns True
        """
        list_buffer = StringListBuffer()
        list_buffer.set(next_list)

        return bool(Library.framework().MaaResourceOverrideNext(self._handle, name.encode(), list_buffer._handle))

    def override_image(self, image_name: str, image: numpy.ndarray) -> bool:
        """覆盖图片 / Override the image corresponding to image_name

        Args:
            image_name: 图片名 / Image name
            image: 图片数据 / Image data

        Returns:
            bool: 总是返回 True / Always returns True
        """
        image_buffer = ImageBuffer()
        image_buffer.set(image)

        return bool(
            Library.framework().MaaResourceOverrideImage(self._handle, image_name.encode(), image_buffer._handle)
        )

    def get_node_data(self, name: str) -> Optional[dict[str, Any]]:
        """获取任务当前的定义 / Get the current definition of task

        Args:
            name: 任务名 / Task name

        Returns:
            Optional[Dict]: 任务定义字典，如果不存在则返回 None / Task definition dict, or None if not exists
        """
        string_buffer = StringBuffer()
        if not Library.framework().MaaResourceGetNodeData(self._handle, name.encode(), string_buffer._handle):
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

    def get_default_recognition_param(self, reco_type: JRecognitionType) -> Optional[JRecognitionParam]:
        """获取指定识别类型的默认参数 / Get default parameters for specified recognition type

        Args:
            reco_type: 识别类型 / Recognition type

        Returns:
            Optional[JRecognitionParam]: 默认参数对象，如果不存在则返回 None
            Default parameter object, or None if not exists
        """
        string_buffer = StringBuffer()
        if not Library.framework().MaaResourceGetDefaultRecognitionParam(
            self._handle, reco_type.encode(), string_buffer._handle
        ):
            return None

        data = string_buffer.get()
        if not data:
            return None

        try:
            param_data = json.loads(data)
            return JPipelineParser._parse_recognition_param(reco_type, param_data)
        except (json.JSONDecodeError, ValueError):
            return None

    def get_default_action_param(self, action_type: JActionType) -> Optional[JActionParam]:
        """获取指定动作类型的默认参数 / Get default parameters for specified action type

        Args:
            action_type: 动作类型 / Action type

        Returns:
            Optional[JActionParam]: 默认参数对象，如果不存在则返回 None
            Default parameter object, or None if not exists
        """
        string_buffer = StringBuffer()
        if not Library.framework().MaaResourceGetDefaultActionParam(
            self._handle, action_type.encode(), string_buffer._handle
        ):
            return None

        data = string_buffer.get()
        if not data:
            return None

        try:
            param_data = json.loads(data)
            return JPipelineParser._parse_action_param(action_type, param_data)
        except (json.JSONDecodeError, ValueError):
            return None

    @property
    def loaded(self) -> bool:
        """判断是否加载正常 / Check if resources loaded normally

        Returns:
            bool: 是否已加载 / Whether loaded
        """
        return bool(Library.framework().MaaResourceLoaded(self._handle))

    def clear(self) -> bool:
        """清除已加载内容 / Clear loaded content

        如果资源正在加载中，此方法会失败
        This method will fail if resources are currently loading

        Returns:
            bool: 成功返回 True，如果正在加载中则返回 False / Returns True on success, False if currently loading
        """
        return bool(Library.framework().MaaResourceClear(self._handle))

    def use_cpu(self) -> bool:
        """使用 CPU 进行推理 / Use CPU for inference

        Returns:
            bool: 是否成功 / Whether successful
        """
        return self.set_inference(MaaInferenceExecutionProviderEnum.CPU, MaaInferenceDeviceEnum.CPU)

    def use_directml(self, device_id: int = MaaInferenceDeviceEnum.Auto) -> bool:
        """使用 DirectML 进行推理 / Use DirectML for inference

        Args:
            device_id: 设备 id，默认为自动选择 / Device id, default is Auto

        Returns:
            bool: 是否成功 / Whether successful
        """
        return self.set_inference(MaaInferenceExecutionProviderEnum.DirectML, device_id)

    def use_webgpu(self, device_id: int = MaaInferenceDeviceEnum.Auto) -> bool:
        """使用 WebGPU 进行推理 / Use WebGPU for inference

        Args:
            device_id: 设备 id，默认为自动选择 / Device id, default is Auto

        Returns:
            bool: 是否成功 / Whether successful
        """
        return self.set_inference(MaaInferenceExecutionProviderEnum.WebGPU, device_id)

    def use_coreml(self, coreml_flag: int = MaaInferenceDeviceEnum.Auto) -> bool:
        """使用 CoreML 进行推理 / Use CoreML for inference

        .. deprecated::
            MaaDeps 不再提供 CoreML，请改用 `use_webgpu`。
            MaaDeps no longer ships CoreML. Use `use_webgpu` instead.

        Args:
            coreml_flag: CoreML 标志，默认为自动选择 / CoreML flag, default is Auto

        Returns:
            bool: 是否成功 / Whether successful
        """
        warnings.warn(
            "use_coreml is deprecated, MaaDeps no longer ships CoreML; use use_webgpu instead",
            DeprecationWarning,
            stacklevel=2,
        )
        return self.set_inference(MaaInferenceExecutionProviderEnum.CoreML, coreml_flag)

    def use_ncnn(self) -> bool:
        """使用 NCNN (CPU) 进行推理 / Use NCNN (CPU) for inference

        仅 Android 可用，其他平台返回 False。需在加载资源前调用。
        Only available on Android, returns False on other platforms. Must be called before loading resources.

        Returns:
            bool: 是否成功 / Whether successful
        """
        return self.set_inference(
            MaaInferenceExecutionProviderEnum.NCNN, MaaInferenceDeviceEnum.CPU
        )

    def use_external_backend(
        self, backend_id: str, device_id: int = MaaInferenceDeviceEnum.Auto
    ) -> bool:
        """使用外部推理后端扩展 / Use an external inference backend extension

        Args:
            backend_id: 后端扩展标识（如 "openvino"）/ Backend extension id (e.g. "openvino")
            device_id: 设备选择（CPU=-2, Auto=-1, 或设备索引）/ Device selector

        Returns:
            bool: 是否成功 / Whether successful
        """
        if not backend_id:
            return False
        raw = backend_id.encode("utf-8")
        buf = ctypes.create_string_buffer(raw, len(raw))
        if not bool(
            Library.framework().MaaResourceSetOption(
                self._handle,
                MaaResOptionEnum.InferenceBackend,
                buf,
                len(raw),
            )
        ):
            return False
        return self.set_inference(MaaInferenceExecutionProviderEnum.External, device_id)

    def use_openvino(self, device_id: int = MaaInferenceDeviceEnum.Auto) -> bool:
        """使用 OpenVINO 扩展进行推理 / Use OpenVINO extension for inference

        Args:
            device_id: 设备选择（CPU=-2, Auto=-1, 或设备索引）/ Device selector

        Returns:
            bool: 是否成功 / Whether successful
        """
        return self.use_external_backend("openvino", device_id)

    def use_auto_ep(self) -> bool:
        """自动选择推理执行提供者 / Auto select inference execution provider

        Returns:
            bool: 是否成功 / Whether successful
        """
        return self.set_inference(MaaInferenceExecutionProviderEnum.Auto, MaaInferenceDeviceEnum.Auto)

    def configure_wechat_ocr(self, config: Optional[dict[str, Any]] = None) -> bool:
        """配置微信 OCR 引擎 / Configure the optional WeChat OCR engine.

        本地 Resource 在 post_* 前调用；省略配置以自动发现，clear() 后需重新配置。
        Call on a local Resource before post_*; omit config for discovery. clear() resets it.
        """
        if config is None:
            config = {}
        if not isinstance(config, dict):
            return False
        payload = json.dumps(config, ensure_ascii=False, allow_nan=False).encode("utf-8")
        buffer = ctypes.create_string_buffer(payload)
        return bool(
            Library.framework().MaaResourceSetOption(
                self._handle,
                MaaResOptionEnum.WeChatOCR,
                buffer,
                len(payload),
            )
        )

    # not implemented
    # def use_cuda(self, nvidia_gpu_id: int) -> bool:
    #     return self.set_inference(MaaInferenceExecutionProviderEnum.CUDA, nvidia_gpu_id)

    def set_gpu(self, gpu_id: int) -> bool:
        """
        Deprecated, please use `use_directml`, `use_webgpu` or `use_cuda` instead.
        """
        if gpu_id < 0:
            return False
        return self.use_directml(gpu_id)

    def set_cpu(self) -> bool:
        """
        Deprecated, please use `use_cpu` instead.
        """
        return self.use_cpu()

    def set_auto_device(self) -> bool:
        """
        Deprecated, please use `use_auto_ep` instead.
        """
        return self.use_auto_ep()

    def custom_recognition(self, name: str) -> Callable[[type["CustomRecognition"]], type["CustomRecognition"]]:
        """自定义识别器装饰器 / Custom recognition decorator

        Args:
            name: 识别器名称，需与 Pipeline 中的 custom_recognition 字段匹配
            Recognition name, should match the custom_recognition field in Pipeline

        Returns:
            装饰器函数 / Decorator function

        Raises:
            ValueError: 名称为空 / The name is empty
            RuntimeError: 名称已被注册 / The name is already registered
        """

        if not name:
            raise ValueError("Custom name must not be empty")

        def wrapper_recognition(
            recognition: type["CustomRecognition"],
        ) -> type["CustomRecognition"]:
            if not self.register_custom_recognition(name=name, recognition=recognition()):
                raise RuntimeError(f"Custom name is already registered: {name!r}")
            return recognition

        return wrapper_recognition

    def register_custom_recognition(
        self,
        name: str,
        recognition: "CustomRecognition",
    ) -> bool:
        """注册自定义识别器 / Register a custom recognizer

        Args:
            name: 名称 / Name
            recognition: 自定义识别器 / Custom recognizer

        Returns:
            bool: 是否成功 / Whether successful
        """
        success = bool(
            Library.framework().MaaResourceRegisterCustomRecognition(
                self._handle,
                name.encode(),
                recognition.c_handle,
                recognition.c_arg,
            )
        )
        if success:
            # avoid gc
            self._custom_recognition_holder[name] = recognition

        return success

    def unregister_custom_recognition(self, name: str) -> bool:
        """移除自定义识别器 / Remove the custom recognizer

        Args:
            name: 名称 / Name

        Returns:
            bool: 是否成功 / Whether successful
        """
        self._custom_recognition_holder.pop(name, None)

        return bool(
            Library.framework().MaaResourceUnregisterCustomRecognition(
                self._handle,
                name.encode(),
            )
        )

    def clear_custom_recognition(self) -> bool:
        """移除所有自定义识别器 / Remove all custom recognizers

        Returns:
            bool: 是否成功 / Whether successful
        """
        self._custom_recognition_holder.clear()

        return bool(
            Library.framework().MaaResourceClearCustomRecognition(
                self._handle,
            )
        )

    def custom_action(self, name: str) -> Callable[[type["CustomAction"]], type["CustomAction"]]:
        """自定义动作装饰器 / Custom action decorator

        Args:
            name: 动作名称，需与 Pipeline 中的 custom_action 字段匹配
            Action name, should match the custom_action field in Pipeline

        Returns:
            装饰器函数 / Decorator function

        Raises:
            ValueError: 名称为空 / The name is empty
            RuntimeError: 名称已被注册 / The name is already registered
        """

        if not name:
            raise ValueError("Custom name must not be empty")

        def wrapper_action(action: type["CustomAction"]) -> type["CustomAction"]:
            if not self.register_custom_action(name=name, action=action()):
                raise RuntimeError(f"Custom name is already registered: {name!r}")
            return action

        return wrapper_action

    def register_custom_action(self, name: str, action: "CustomAction") -> bool:
        """注册自定义操作 / Register a custom action

        Args:
            name: 名称 / Name
            action: 自定义操作 / Custom action

        Returns:
            bool: 是否成功 / Whether successful
        """
        success = bool(
            Library.framework().MaaResourceRegisterCustomAction(
                self._handle,
                name.encode(),
                action.c_handle,
                action.c_arg,
            )
        )
        if success:
            # avoid gc
            self._custom_action_holder[name] = action

        return success

    def unregister_custom_action(self, name: str) -> bool:
        """移除自定义操作 / Remove the custom action

        Args:
            name: 名称 / Name

        Returns:
            bool: 是否成功 / Whether successful
        """
        self._custom_action_holder.pop(name, None)

        return bool(
            Library.framework().MaaResourceUnregisterCustomAction(
                self._handle,
                name.encode(),
            )
        )

    def clear_custom_action(self) -> bool:
        """移除所有自定义操作 / Remove all custom actions

        Returns:
            bool: 是否成功 / Whether successful
        """
        self._custom_action_holder.clear()

        return bool(
            Library.framework().MaaResourceClearCustomAction(
                self._handle,
            )
        )

    @property
    def node_list(self) -> list[str]:
        """获取任务列表 / Get task list

        Returns:
            list[str]: 任务名列表 / List of task names

        Raises:
            RuntimeError: 如果获取失败
        """
        buffer = StringListBuffer()
        if not Library.framework().MaaResourceGetNodeList(self._handle, buffer._handle):
            raise RuntimeError("Failed to get node list.")
        return buffer.get()

    @property
    def custom_recognition_list(self) -> list[str]:
        """获取已注册的自定义识别器列表 / Get registered custom recognizer list

        Returns:
            list[str]: 自定义识别器名列表 / List of custom recognizer names

        Raises:
            RuntimeError: 如果获取失败
        """
        buffer = StringListBuffer()
        if not Library.framework().MaaResourceGetCustomRecognitionList(self._handle, buffer._handle):
            raise RuntimeError("Failed to get custom recognition list.")
        return buffer.get()

    @property
    def custom_action_list(self) -> list[str]:
        """获取已注册的自定义操作列表 / Get registered custom action list

        Returns:
            list[str]: 自定义操作名列表 / List of custom action names

        Raises:
            RuntimeError: 如果获取失败
        """
        buffer = StringListBuffer()
        if not Library.framework().MaaResourceGetCustomActionList(self._handle, buffer._handle):
            raise RuntimeError("Failed to get custom action list.")
        return buffer.get()

    def get_load_detail(self, res_id: int) -> Optional[dict[str, Any]]:
        """获取已完成加载的诊断快照 / Get a completed load snapshot.

        Available before its terminal notification; cleared by clear().
        Unknown, pending and cleared IDs return None.
        """
        buffer = StringBuffer()
        if not Library.framework().MaaResourceGetLoadDetail(self._handle, res_id, buffer._handle):
            return None
        return json.loads(buffer.get())

    @property
    def hash(self) -> str:
        """获取资源 hash / Get resource hash

        Returns:
            str: 资源 hash / Resource hash

        Raises:
            RuntimeError: 如果获取失败
        """
        buffer = StringBuffer()
        if not Library.framework().MaaResourceGetHash(self._handle, buffer._handle):
            raise RuntimeError("Failed to get hash.")
        return buffer.get()

    _sink_holder: dict[int, "ResourceEventSink"] = {}

    def add_sink(self, sink: "ResourceEventSink") -> Optional[int]:
        """添加资源事件监听器 / Add resource event listener

        Args:
            sink: 事件监听器 / Event sink

        Returns:
            Optional[int]: 监听器 id，失败返回 None / Listener id, or None if failed
        """
        sink_id = int(Library.framework().MaaResourceAddSink(self._handle, *EventSink._gen_c_param(sink)))
        if sink_id == MaaInvalidId:
            return None

        self._sink_holder[sink_id] = sink
        return sink_id

    def remove_sink(self, sink_id: int) -> None:
        """移除资源事件监听器 / Remove resource event listener

        Args:
            sink_id: 监听器 id / Listener id
        """
        Library.framework().MaaResourceRemoveSink(self._handle, sink_id)
        self._sink_holder.pop(sink_id)

    def clear_sinks(self) -> None:
        """清除所有资源事件监听器 / Clear all resource event listeners"""
        Library.framework().MaaResourceClearSinks(self._handle)

    ### private ###

    def set_inference(self, execution_provider: int, device_id: int) -> bool:
        cep = ctypes.c_int32(execution_provider)
        cdevice = ctypes.c_int32(device_id)
        return bool(
            Library.framework().MaaResourceSetOption(
                self._handle,
                MaaResOptionEnum.InferenceExecutionProvider,
                ctypes.pointer(cep),
                ctypes.sizeof(ctypes.c_int32),
            )
        ) and bool(
            Library.framework().MaaResourceSetOption(
                self._handle,
                MaaResOptionEnum.InferenceDevice,
                ctypes.pointer(cdevice),
                ctypes.sizeof(ctypes.c_int32),
            )
        )

    def _status(self, id: int) -> ctypes.c_int32:
        return Library.framework().MaaResourceStatus(self._handle, id)

    def _wait(self, id: int) -> ctypes.c_int32:
        return Library.framework().MaaResourceWait(self._handle, id)

    _api_properties_initialized: bool = False

    @staticmethod
    def _set_api_properties():
        if Resource._api_properties_initialized:
            return

        with Library._api_lock:
            if Resource._api_properties_initialized:
                return

            Resource._assign_api_properties()
            Resource._api_properties_initialized = True

    @staticmethod
    def _assign_api_properties() -> None:
        Library.framework().MaaResourceCreate.restype = MaaResourceHandle
        Library.framework().MaaResourceCreate.argtypes = []

        Library.framework().MaaResourceDestroy.restype = None
        Library.framework().MaaResourceDestroy.argtypes = [MaaResourceHandle]

        Library.framework().MaaResourcePostBundle.restype = MaaResId
        Library.framework().MaaResourcePostBundle.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourcePostOcrModel.restype = MaaResId
        Library.framework().MaaResourcePostOcrModel.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourcePostPipeline.restype = MaaResId
        Library.framework().MaaResourcePostPipeline.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourcePostImage.restype = MaaResId
        Library.framework().MaaResourcePostImage.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourceStatus.restype = MaaStatus
        Library.framework().MaaResourceStatus.argtypes = [
            MaaResourceHandle,
            MaaResId,
        ]

        Library.framework().MaaResourceWait.restype = MaaStatus
        Library.framework().MaaResourceWait.argtypes = [
            MaaResourceHandle,
            MaaResId,
        ]

        Library.framework().MaaResourceLoaded.restype = MaaBool
        Library.framework().MaaResourceLoaded.argtypes = [MaaResourceHandle]

        Library.framework().MaaResourceClear.restype = MaaBool
        Library.framework().MaaResourceClear.argtypes = [MaaResourceHandle]

        Library.framework().MaaResourceOverridePipeline.restype = MaaBool
        Library.framework().MaaResourceOverridePipeline.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourceOverrideNext.restype = MaaBool
        Library.framework().MaaResourceOverrideNext.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
            MaaStringListBufferHandle,
        ]

        Library.framework().MaaResourceOverrideImage.restype = MaaBool
        Library.framework().MaaResourceOverrideImage.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
            MaaImageBufferHandle,
        ]

        Library.framework().MaaResourceGetNodeData.restype = MaaBool
        Library.framework().MaaResourceGetNodeData.argtypes = [
            MaaContextHandle,
            ctypes.c_char_p,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaResourceGetLoadDetail.restype = MaaBool
        Library.framework().MaaResourceGetLoadDetail.argtypes = [
            MaaResourceHandle, MaaResId, MaaStringBufferHandle,
        ]

        Library.framework().MaaResourceGetHash.restype = MaaBool
        Library.framework().MaaResourceGetHash.argtypes = [
            MaaResourceHandle,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaResourceSetOption.restype = MaaBool
        Library.framework().MaaResourceSetOption.argtypes = [
            MaaResourceHandle,
            MaaResOption,
            MaaOptionValue,
            MaaOptionValueSize,
        ]

        Library.framework().MaaResourceRegisterCustomRecognition.restype = MaaBool
        Library.framework().MaaResourceRegisterCustomRecognition.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
            MaaCustomRecognitionCallback,
            ctypes.c_void_p,
        ]

        Library.framework().MaaResourceUnregisterCustomRecognition.restype = MaaBool
        Library.framework().MaaResourceUnregisterCustomRecognition.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourceClearCustomRecognition.restype = MaaBool
        Library.framework().MaaResourceClearCustomRecognition.argtypes = [
            MaaResourceHandle,
        ]

        Library.framework().MaaResourceRegisterCustomAction.restype = MaaBool
        Library.framework().MaaResourceRegisterCustomAction.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
            MaaCustomActionCallback,
            ctypes.c_void_p,
        ]

        Library.framework().MaaResourceUnregisterCustomAction.restype = MaaBool
        Library.framework().MaaResourceUnregisterCustomAction.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
        ]

        Library.framework().MaaResourceClearCustomAction.restype = MaaBool
        Library.framework().MaaResourceClearCustomAction.argtypes = [
            MaaResourceHandle,
        ]

        Library.framework().MaaResourceGetNodeList.restype = MaaBool
        Library.framework().MaaResourceGetNodeList.argtypes = [
            MaaResourceHandle,
            MaaStringListBufferHandle,
        ]

        Library.framework().MaaResourceGetCustomRecognitionList.restype = MaaBool
        Library.framework().MaaResourceGetCustomRecognitionList.argtypes = [
            MaaResourceHandle,
            MaaStringListBufferHandle,
        ]

        Library.framework().MaaResourceGetCustomActionList.restype = MaaBool
        Library.framework().MaaResourceGetCustomActionList.argtypes = [
            MaaResourceHandle,
            MaaStringListBufferHandle,
        ]

        Library.framework().MaaResourceGetDefaultRecognitionParam.restype = MaaBool
        Library.framework().MaaResourceGetDefaultRecognitionParam.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaResourceGetDefaultActionParam.restype = MaaBool
        Library.framework().MaaResourceGetDefaultActionParam.argtypes = [
            MaaResourceHandle,
            ctypes.c_char_p,
            MaaStringBufferHandle,
        ]

        Library.framework().MaaResourceAddSink.restype = MaaSinkId
        Library.framework().MaaResourceAddSink.argtypes = [
            MaaResourceHandle,
            MaaEventCallback,
            ctypes.c_void_p,
        ]

        Library.framework().MaaResourceRemoveSink.restype = None
        Library.framework().MaaResourceRemoveSink.argtypes = [
            MaaResourceHandle,
            MaaSinkId,
        ]

        Library.framework().MaaResourceClearSinks.restype = None
        Library.framework().MaaResourceClearSinks.argtypes = [MaaResourceHandle]


class ResourceEventSink(EventSink):
    @dataclass
    class ResourceLoadingDetail:
        res_id: int
        path: str
        type: str
        hash: str
        status: Optional[int] = None
        errors: Optional[list[dict[str, Any]]] = None

    def on_resource_loading(
        self,
        resource: Resource,
        noti_type: NotificationType,
        detail: ResourceLoadingDetail,
    ):
        pass

    def on_raw_notification(self, resource: Resource, msg: str, details: dict[str, Any]) -> None:
        pass

    def _on_raw_notification(self, handle: ctypes.c_void_p, msg: str, details: dict[str, Any]) -> None:
        resource = Resource(handle=handle)
        self.on_raw_notification(resource, msg, details)

        noti_type = EventSink._notification_type(msg)
        if msg.startswith("Resource.Loading"):
            detail = self.ResourceLoadingDetail(
                res_id=details["res_id"],
                path=details["path"],
                type=details.get("type", "Bundle"),
                hash=details["hash"],
                status=details.get("status"),
                errors=details.get("errors"),
            )
            self.on_resource_loading(resource, noti_type, detail)

        else:
            self.on_unknown_notification(resource, msg, details)
