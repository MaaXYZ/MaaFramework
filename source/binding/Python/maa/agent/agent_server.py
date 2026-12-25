import ctypes
from typing import TYPE_CHECKING, Callable

from ..define import *
from ..event_sink import EventSink
from ..library import Library

if TYPE_CHECKING:
    from ..context import ContextEventSink
    from ..controller import ControllerEventSink
    from ..custom_action import CustomAction
    from ..custom_recognition import CustomRecognition
    from ..resource import ResourceEventSink
    from ..tasker import TaskerEventSink


class AgentServer:
    """Agent 服务端 / Agent server

    用于在独立进程中托管自定义识别器和动作，与 AgentClient 配合使用。
    这允许将复杂的自定义逻辑与主程序分离运行。
    Used to host custom recognitions and actions in a separate process, working with AgentClient.
    This allows separating complex custom logic from the main program.

    Example:
        @AgentServer.custom_recognition("MyReco")
        class MyRecognition(CustomRecognition):
            def analyze(self, context, argv):
                return (100, 100, 50, 50)

        AgentServer.start_up(sock_id)
        AgentServer.join()
    """

    @staticmethod
    def custom_recognition(
        name: str,
    ) -> Callable[[type["CustomRecognition"]], type["CustomRecognition"]]:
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
            if not AgentServer.register_custom_recognition(name=name, recognition=recognition()):
                raise RuntimeError(f"Custom name is already registered: {name!r}")
            return recognition

        return wrapper_recognition

    _custom_recognition_holder: dict[str, "CustomRecognition"] = {}

    @staticmethod
    def register_custom_recognition(
        name: str,
        recognition: "CustomRecognition",
    ) -> bool:
        """注册自定义识别器 / Register custom recognition

        Args:
            name: 识别器名称 / Recognition name
            recognition: 自定义识别器实例 / Custom recognition instance

        Returns:
            bool: 是否成功 / Whether successful
        """

        AgentServer._set_api_properties()

        success = bool(
            Library.agent_server().MaaAgentServerRegisterCustomRecognition(
                name.encode(),
                recognition.c_handle,
                recognition.c_arg,
            )
        )
        if success:
            # avoid gc
            AgentServer._custom_recognition_holder[name] = recognition

        return success

    @staticmethod
    def custom_action(
        name: str,
    ) -> Callable[[type["CustomAction"]], type["CustomAction"]]:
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
            if not AgentServer.register_custom_action(name=name, action=action()):
                raise RuntimeError(f"Custom name is already registered: {name!r}")
            return action

        return wrapper_action

    _custom_action_holder: dict[str, "CustomAction"] = {}

    @staticmethod
    def register_custom_action(name: str, action: "CustomAction") -> bool:
        """注册自定义动作 / Register custom action

        Args:
            name: 动作名称 / Action name
            action: 自定义动作实例 / Custom action instance

        Returns:
            bool: 是否成功 / Whether successful
        """

        AgentServer._set_api_properties()

        success = bool(
            Library.agent_server().MaaAgentServerRegisterCustomAction(
                name.encode(),
                action.c_handle,
                action.c_arg,
            )
        )
        if success:
            # avoid gc
            AgentServer._custom_action_holder[name] = action

        return success

    @staticmethod
    def start_up(identifier: str) -> bool:
        """启动 Agent 服务 / Start Agent service

        Args:
            identifier: 连接标识符，用于与 AgentClient 匹配
            Connection identifier for matching with AgentClient

        Returns:
            bool: 是否成功 / Whether successful
        """

        AgentServer._set_api_properties()

        return bool(Library.agent_server().MaaAgentServerStartUp(identifier.encode()))

    @staticmethod
    def shut_down() -> None:
        """关闭 Agent 服务并释放通信资源 / Shut down Agent service and release transport resources

        若已调用 start_up，应在进程退出或卸载动态库前显式调用；
        仅注册自定义识别器/动作或事件监听器而未启动服务时，无需调用。
        If start_up has been called, invoke this explicitly before process exit
        or unloading the shared library; it is not required when only registering
        custom recognitions/actions or event sinks without starting the server.
        """

        AgentServer._set_api_properties()

        Library.agent_server().MaaAgentServerShutDown()

    @staticmethod
    def join() -> None:
        """等待 Agent 服务结束 / Wait for Agent service to end

        阻塞当前线程直到服务结束。
        Blocks the current thread until the service ends.
        """

        AgentServer._set_api_properties()

        Library.agent_server().MaaAgentServerJoin()

    @staticmethod
    def detach() -> None:
        """分离 Agent 服务 / Detach Agent service

        允许服务在后台运行而不阻塞。
        Allows the service to run in the background without blocking.
        """

        AgentServer._set_api_properties()

        Library.agent_server().MaaAgentServerDetach()

    _sink_holder: dict[int, "EventSink"] = {}

    @staticmethod
    def resource_sink() -> Callable[[type["ResourceEventSink"]], type["ResourceEventSink"]]:
        """资源事件监听器装饰器 / Resource event sink decorator

        Returns:
            装饰器函数 / Decorator function
        """

        def wrapper_sink(
            sink: type["ResourceEventSink"],
        ) -> type["ResourceEventSink"]:
            AgentServer.add_resource_sink(sink=sink())
            return sink

        return wrapper_sink

    @staticmethod
    def add_resource_sink(sink: "ResourceEventSink") -> None:
        """添加资源事件监听器 / Add resource event sink

        Args:
            sink: 资源事件监听器 / Resource event sink
        """
        sink_id = int(Library.agent_server().MaaAgentServerAddResourceSink(*EventSink._gen_c_param(sink)))
        if sink_id == MaaInvalidId:
            return None

        AgentServer._sink_holder[sink_id] = sink

    @staticmethod
    def controller_sink() -> Callable[[type["ControllerEventSink"]], type["ControllerEventSink"]]:
        """控制器事件监听器装饰器 / Controller event sink decorator

        Returns:
            装饰器函数 / Decorator function
        """

        def wrapper_sink(
            sink: type["ControllerEventSink"],
        ) -> type["ControllerEventSink"]:
            AgentServer.add_controller_sink(sink=sink())
            return sink

        return wrapper_sink

    @staticmethod
    def add_controller_sink(sink: "ControllerEventSink") -> None:
        """添加控制器事件监听器 / Add controller event sink

        Args:
            sink: 控制器事件监听器 / Controller event sink
        """
        sink_id = int(Library.agent_server().MaaAgentServerAddControllerSink(*EventSink._gen_c_param(sink)))
        if sink_id == MaaInvalidId:
            return None

        AgentServer._sink_holder[sink_id] = sink

    @staticmethod
    def tasker_sink() -> Callable[[type["TaskerEventSink"]], type["TaskerEventSink"]]:
        """任务器事件监听器装饰器 / Tasker event sink decorator

        Returns:
            装饰器函数 / Decorator function
        """

        def wrapper_sink(sink: type["TaskerEventSink"]) -> type["TaskerEventSink"]:
            AgentServer.add_tasker_sink(sink=sink())
            return sink

        return wrapper_sink

    @staticmethod
    def add_tasker_sink(sink: "TaskerEventSink") -> None:
        """添加任务器事件监听器 / Add tasker event sink

        Args:
            sink: 任务器事件监听器 / Tasker event sink
        """
        sink_id = int(Library.agent_server().MaaAgentServerAddTaskerSink(*EventSink._gen_c_param(sink)))
        if sink_id == MaaInvalidId:
            return None

        AgentServer._sink_holder[sink_id] = sink

    @staticmethod
    def context_sink() -> Callable[[type["ContextEventSink"]], type["ContextEventSink"]]:
        """上下文事件监听器装饰器 / Context event sink decorator

        Returns:
            装饰器函数 / Decorator function
        """

        def wrapper_sink(sink: type["ContextEventSink"]) -> type["ContextEventSink"]:
            AgentServer.add_context_sink(sink=sink())
            return sink

        return wrapper_sink

    @staticmethod
    def add_context_sink(sink: "ContextEventSink") -> None:
        """添加上下文事件监听器 / Add context event sink

        Args:
            sink: 上下文事件监听器 / Context event sink
        """
        sink_id = int(Library.agent_server().MaaAgentServerAddContextSink(*EventSink._gen_c_param(sink)))
        if sink_id == MaaInvalidId:
            return None

        AgentServer._sink_holder[sink_id] = sink

    _api_properties_initialized: bool = False

    @staticmethod
    def _set_api_properties():
        if AgentServer._api_properties_initialized:
            return

        with Library._api_lock:
            if AgentServer._api_properties_initialized:
                return

            AgentServer._assign_api_properties()
            AgentServer._api_properties_initialized = True

    @staticmethod
    def _assign_api_properties() -> None:
        Library.agent_server().MaaAgentServerRegisterCustomRecognition.restype = MaaBool
        Library.agent_server().MaaAgentServerRegisterCustomRecognition.argtypes = [
            ctypes.c_char_p,
            MaaCustomRecognitionCallback,
            ctypes.c_void_p,
        ]

        Library.agent_server().MaaAgentServerRegisterCustomAction.restype = MaaBool
        Library.agent_server().MaaAgentServerRegisterCustomAction.argtypes = [
            ctypes.c_char_p,
            MaaCustomActionCallback,
            ctypes.c_void_p,
        ]

        Library.agent_server().MaaAgentServerStartUp.restype = MaaBool
        Library.agent_server().MaaAgentServerStartUp.argtypes = [
            ctypes.c_char_p,
        ]

        Library.agent_server().MaaAgentServerShutDown.restype = None
        Library.agent_server().MaaAgentServerShutDown.argtypes = []

        Library.agent_server().MaaAgentServerJoin.restype = None
        Library.agent_server().MaaAgentServerJoin.argtypes = []

        Library.agent_server().MaaAgentServerDetach.restype = None
        Library.agent_server().MaaAgentServerDetach.argtypes = []

        Library.agent_server().MaaAgentServerAddResourceSink.restype = MaaSinkId
        Library.agent_server().MaaAgentServerAddResourceSink.argtypes = [
            MaaEventCallback,
            ctypes.c_void_p,
        ]

        Library.agent_server().MaaAgentServerAddControllerSink.restype = MaaSinkId
        Library.agent_server().MaaAgentServerAddControllerSink.argtypes = [
            MaaEventCallback,
            ctypes.c_void_p,
        ]

        Library.agent_server().MaaAgentServerAddTaskerSink.restype = MaaSinkId
        Library.agent_server().MaaAgentServerAddTaskerSink.argtypes = [
            MaaEventCallback,
            ctypes.c_void_p,
        ]

        Library.agent_server().MaaAgentServerAddContextSink.restype = MaaSinkId
        Library.agent_server().MaaAgentServerAddContextSink.argtypes = [
            MaaEventCallback,
            ctypes.c_void_p,
        ]
