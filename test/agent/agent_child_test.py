"""
AgentServer 端测试

测试范围:
1. AgentServer: 注册自定义识别器/动作、事件监听器、生命周期管理
2. Context: run_task/run_recognition/run_action、override_*、clone、anchor、hit_count
3. Tasker: get_*_detail、running/stopping/post_stop、clear_cache
4. Resource: get_node_data、node_list、custom_*_list、hash、override_*
5. Controller: 各种输入操作、post_key_down/up、post_scroll
"""

import argparse
import io
import os
from pathlib import Path
import sys
import time

# Fix encoding issues on Windows (cp1252 cannot encode some Unicode characters)
if sys.stdout.encoding != "utf-8":
    sys.stdout = io.TextIOWrapper(sys.stdout.buffer, encoding="utf-8", errors="replace")
if sys.stderr.encoding != "utf-8":
    sys.stderr = io.TextIOWrapper(sys.stderr.buffer, encoding="utf-8", errors="replace")

parser = argparse.ArgumentParser(
    description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False
)
parser.add_argument("binding_dir", type=Path)
parser.add_argument("install_dir", type=Path)
parser.add_argument("resource_load_id", type=int, nargs="?", help="Resource load job ID for the server test")
parser.add_argument("socket_id", nargs="?", help="IPC identifier or TCP port for the server test")
parser.add_argument("--register-only", action="store_true", help="Register callbacks and exit without starting the server")
parser.add_argument(
    "--reset-winsock", action="store_true", help="Reset Winsock before exit (Windows only, requires --register-only)"
)
args = parser.parse_args()

if args.reset_winsock and (not args.register_only or sys.platform != "win32"):
    parser.error("--reset-winsock requires --register-only on Windows")
if args.register_only:
    if args.resource_load_id is not None or args.socket_id is not None:
        parser.error("--register-only cannot be used with resource_load_id or socket_id")
elif args.resource_load_id is None or not args.socket_id:
    parser.error("resource_load_id and socket_id are required unless --register-only is set")

binding_dir = args.binding_dir.resolve()
install_dir = args.install_dir.resolve()

os.environ["MAAFW_BINARY_PATH"] = str(f"{install_dir}/bin")
print(f"binding_dir: {binding_dir}")
print(f"install_dir: {install_dir}")

if str(binding_dir) not in sys.path:
    sys.path.insert(0, str(binding_dir))

import numpy

# Must be imported first
from maa.agent.agent_server import AgentServer

from maa.resource import ResourceEventSink
from maa.controller import BrowserController, ControllerEventSink
from maa.tasker import Tasker, TaskerEventSink
from maa.context import Context, ContextEventSink
from maa.custom_action import CustomAction
from maa.custom_recognition import CustomRecognition
from maa.library import Library
from maa.pipeline import JRecognitionType, JActionType, JOCR, JClick
from agent_test_utils import (
    FAST_REC_BOX,
    NESTED_REC_BOX,
    SLOW_REC_SECONDS,
    record_sink_event,
    signal_server_ready,
)
from remote_contract import REMOTE_CONTRACT_CASES


analyzed: bool = False
runned: bool = False


def main():
    if args.register_only:
        if args.reset_winsock:
            reset_winsock()
        return

    print(f"AgentServer MaaFw Version: {Library.version()}")
    Tasker.set_log_dir(install_dir / "bin" / "debug")

    try:
        BrowserController("chosen")
    except RuntimeError as error:
        assert "Failed to create browser controller" in str(error)
    else:
        raise AssertionError("AgentServer must not create a browser controller")

    assert AgentServer.start_up(args.socket_id)
    signal_server_ready()
    AgentServer.join()
    AgentServer.shut_down()


@AgentServer.custom_recognition("MyRec")
class MyRecognition(CustomRecognition):

    def analyze(
        self,
        context: Context,
        argv: CustomRecognition.AnalyzeArg,
    ) -> CustomRecognition.AnalyzeResult:
        print(
            f"on MyRecognition.analyze, context: {context}, image: {argv.image.shape}, "
            f"task_detail: {argv.task_detail}, reco_name: {argv.custom_recognition_name}, "
            f"reco_param: {argv.custom_recognition_param}"
        )

        # ============================================================
        # Context API 测试
        # ============================================================
        entry = "ColorMatch"
        ppover = {
            "ColorMatch": {
                "recognition": "ColorMatch",
                "lower": [100, 100, 100],
                "upper": [255, 255, 255],
                "action": "Click",
            }
        }

        # 测试 run_task
        context.run_task(entry, ppover)

        # 测试 run_action
        action_detail = context.run_action(
            entry, [114, 514, 191, 810], "RunAction Detail", ppover
        )
        print(f"  action_detail: {action_detail}")

        # 测试 run_recognition
        reco_detail = context.run_recognition(entry, argv.image, ppover)
        print(f"  reco_detail: {reco_detail}")

        # 测试 run_recognition_direct
        reco_direct_detail = context.run_recognition_direct(
            JRecognitionType.OCR, JOCR(), argv.image
        )
        print(f"  reco_direct_detail: {reco_direct_detail}")

        # 测试 run_action_direct
        action_direct_detail = context.run_action_direct(
            JActionType.Click, JClick(), (100, 100, 50, 50), ""
        )
        print(f"  action_direct_detail: {action_direct_detail}")

        # 测试 clone 和 override
        new_ctx = context.clone()
        new_ctx.override_pipeline({"TaskA": {}, "TaskB": {}})
        new_ctx.override_next(argv.node_name, ["TaskA", "TaskB"])

        # 测试 get_node_data (Context 级别)
        node_data = new_ctx.get_node_data(argv.node_name)
        print(
            f"  ctx.get_node_data keys: {list(node_data.keys()) if node_data else None}"
        )

        # 测试 anchor API
        new_ctx.set_anchor("test_anchor", "TaskA")
        anchor_result = new_ctx.get_anchor("test_anchor")
        print(f"  anchor_result: {anchor_result}")
        assert (
            anchor_result == "TaskA"
        ), f"anchor should be 'TaskA', got {anchor_result}"

        # 测试 hit count API
        hit_count = new_ctx.get_hit_count(argv.node_name)
        print(f"  hit_count: {hit_count}")
        new_ctx.clear_hit_count(argv.node_name)

        # 测试 wait_freezes API（参数校验：time 和 wait_freezes_param.time 同时为零应返回 false）
        from maa.pipeline import JWaitFreezes
        wait_result = new_ctx.wait_freezes(time=0, wait_freezes_param=JWaitFreezes(time=0))
        print(f"  wait_freezes (both zero): {wait_result}")
        assert (
            not wait_result
        ), "wait_freezes should return false when both time are zero"

        # 测试 override_image (Context 级别)
        test_image = numpy.zeros((100, 100, 3), dtype=numpy.uint8)
        new_ctx.override_image("test_image", test_image)

        # 测试 get_task_job
        task_job = new_ctx.get_task_job()
        print(f"  task_job: {task_job}")
        new_task_detail = task_job.get()
        print(
            f"  task_detail entry: {new_task_detail.entry if new_task_detail else None}"
        )

        # ============================================================
        # Tasker API 测试 (通过 context.tasker)
        # ============================================================
        tasker = new_ctx.tasker
        print(f"  tasker.inited: {tasker.inited}")

        # 测试 get_latest_node
        node_detail = tasker.get_latest_node("ColorMatch")
        print(f"  latest_node ColorMatch: {node_detail}")

        # 测试 running 和 stopping
        print(f"  tasker.running: {tasker.running}")
        print(f"  tasker.stopping: {tasker.stopping}")

        # 测试 override_pipeline (通过 job 对象)
        task_job = new_ctx.get_task_job()
        override_result = task_job.override_pipeline(
            {"TestOverride": {"action": "DoNothing"}}
        )
        print(f"  task_job.override_pipeline result: {override_result}")

        # ============================================================
        # Resource API 测试 (通过 context.tasker.resource)
        # ============================================================
        resource = tasker.resource

        load_detail = resource.get_load_detail(args.resource_load_id)
        assert load_detail is not None
        assert load_detail["errors"] == []
        assert load_detail["res_id"] == args.resource_load_id
        assert resource.get_load_detail(0) is None

        # 测试 loaded (valid) 属性
        print(f"  resource.loaded: {resource.loaded}")

        # 测试 get_node_data (Resource 级别)
        res_node_data = resource.get_node_data(argv.node_name)
        print(
            f"  res.get_node_data keys: {list(res_node_data.keys()) if res_node_data else None}"
        )

        # 测试 hash 属性
        res_hash = resource.hash
        print(f"  resource.hash: {res_hash[:16] if res_hash else None}...")

        # 测试 node_list
        node_list = resource.node_list
        print(f"  resource.node_list count: {len(node_list)}")

        # 测试 custom_recognition_list 和 custom_action_list
        reco_list = resource.custom_recognition_list
        action_list = resource.custom_action_list
        print(f"  custom_recognition_list: {reco_list}")
        print(f"  custom_action_list: {action_list}")
        assert "MyRec" in reco_list, "MyRec should be in custom_recognition_list"
        assert "MyAct" in action_list, "MyAct should be in custom_action_list"

        # 测试 get_default_recognition_param
        ocr_default = resource.get_default_recognition_param(JRecognitionType.OCR)
        print(f"  ocr_default: {ocr_default}")
        assert (
            ocr_default is not None
        ), "get_default_recognition_param should return value"

        # 测试 get_default_action_param
        click_default = resource.get_default_action_param(JActionType.Click)
        print(f"  click_default: {click_default}")
        assert click_default is not None, "get_default_action_param should return value"

        global analyzed
        analyzed = True

        return CustomRecognition.AnalyzeResult(
            box=(11, 4, 5, 14),
            detail={
                "message": "Hello World!",
                "$all": [
                    {"box": [11, 4, 5, 14], "detail": {"message": "first"}},
                    {"box": [21, 24, 25, 34], "detail": {"message": "second"}},
                ],
            },
        )


@AgentServer.custom_action("MyAct")
class MyAction(CustomAction):
    def run(
        self,
        context: Context,
        argv: CustomAction.RunArg,
    ) -> CustomAction.RunResult:
        print(
            f"on MyAction.run, context: {context}, task_detail: {argv.task_detail}, "
            f"action_name: {argv.custom_action_name}, action_param: {argv.custom_action_param}, "
            f"box: {argv.box}, reco_detail: {argv.reco_detail}"
        )

        # ============================================================
        # Controller API 测试 (通过 context.tasker.controller)
        # ============================================================
        controller = context.tasker.controller

        # 测试 connected 和 uuid
        connected = controller.connected
        uuid = controller.uuid
        print(f"  connected: {connected}, uuid: {uuid}")

        # 测试 post_screencap
        new_image = controller.post_screencap().wait().get()
        print(f"  new_image: {new_image.shape}")

        # 测试 cached_image
        cached_image = controller.cached_image
        print(f"  cached_image shape: {cached_image.shape}")

        # 测试 resolution (需要在首次截图后才能获取有效值)
        resolution = controller.resolution
        print(f"  resolution: {resolution}")
        assert isinstance(resolution, tuple), "resolution should be a tuple"
        assert len(resolution) == 2, "resolution should have 2 elements"

        # 测试 info
        info = controller.info
        print(f"  info: {info}")
        assert isinstance(info, dict), "info should be a dict"
        assert "type" in info, "info should contain 'type'"
        assert isinstance(info["type"], str), "info['type'] should be a str"
        assert info["type"] == "dbg", "info['type'] should be 'dbg'"
        assert (
            "image_count" in info or "record_count" in info
        ), "info should contain at least 'image_count' or 'record_count'"

        # 测试基本输入操作
        controller.post_click(191, 98).wait()
        controller.post_swipe(100, 200, 300, 400, 100).wait()
        controller.post_input_text("Hello World!").wait()
        controller.post_click_key(32).wait()

        # 测试触摸操作
        controller.post_touch_down(1, 100, 100, 0).wait()
        controller.post_touch_move(1, 200, 200, 0).wait()
        controller.post_touch_up(1).wait()

        # 测试按键操作
        controller.post_key_down(65).wait()
        controller.post_key_up(65).wait()

        # 测试滚动操作
        assert not controller.post_scroll(0, 120).wait().succeeded

        # 测试应用操作
        controller.post_start_app("aaa")
        controller.post_stop_app("bbb")

        # 测试 inactive 操作
        controller.post_inactive().wait()

        # ============================================================
        # Controller set_option 测试 (通过 RemoteController 远程调用)
        # ============================================================

        # 测试 set_screenshot_target_long_side
        result = controller.set_screenshot_target_long_side(1280)
        print(f"  set_screenshot_target_long_side(1280): {result}")
        assert result, "set_screenshot_target_long_side should succeed"

        # 测试 set_screenshot_target_short_side
        result = controller.set_screenshot_target_short_side(720)
        print(f"  set_screenshot_target_short_side(720): {result}")
        assert result, "set_screenshot_target_short_side should succeed"

        # 测试 set_screenshot_use_raw_size
        result = controller.set_screenshot_use_raw_size(False)
        print(f"  set_screenshot_use_raw_size(False): {result}")
        assert result, "set_screenshot_use_raw_size should succeed"

        # 测试 set_screenshot_resize_method (INTER_LINEAR=1)
        result = controller.set_screenshot_resize_method(1)
        print(f"  set_screenshot_resize_method(1): {result}")
        assert result, "set_screenshot_resize_method should succeed"

        # 恢复默认值
        controller.set_screenshot_resize_method(3)

        # 测试 set_background_managed_keys (non-Win32, should fail)
        result = controller.set_background_managed_keys([0x57, 0x41])
        print(f"  set_background_managed_keys([0x57, 0x41]): {result}")
        assert (
            not result
        ), "set_background_managed_keys should fail for non-Win32 controller"

        # ============================================================
        # Tasker API 补充测试 (详情获取)
        # ============================================================
        tasker = context.tasker

        # 获取当前任务详情用于后续测试
        task_job = context.get_task_job()
        task_detail = task_job.get()

        if task_detail:
            print(
                f"  task_detail: entry={task_detail.entry}, status={task_detail.status}"
            )

            # 测试 get_task_detail
            fetched_task_detail = tasker.get_task_detail(task_detail.task_id)
            print(
                f"  get_task_detail: {fetched_task_detail.entry if fetched_task_detail else None}"
            )

            # 测试 get_node_detail
            if task_detail.nodes:
                node = task_detail.nodes[0]
                node_detail = tasker.get_node_detail(node.node_id)
                print(f"  get_node_detail: {node_detail.name if node_detail else None}")

                # 测试 get_recognition_detail
                if node.recognition:
                    reco_detail = tasker.get_recognition_detail(
                        node.recognition.reco_id
                    )
                    print(
                        f"  get_recognition_detail: {reco_detail.name if reco_detail else None}"
                    )

        # 测试 clear_cache
        assert tasker.clear_cache()
        retained = tasker.get_task_detail(argv.task_detail.task_id)
        assert retained is not None and retained.status.running
        assert retained.entry == argv.task_detail.entry
        assert not retained.node_id_list
        # Cloned contexts still need the parent's task detail for custom callbacks.
        nested = context.clone().run_recognition(
            "CacheAfterClear",
            controller.cached_image,
            {"CacheAfterClear": {"recognition": "Custom", "custom_recognition": "FastRec"}},
        )
        assert nested is not None and nested.hit
        print("  tasker.clear_cache() called")

        global runned
        runned = True

        return CustomAction.RunResult(success=True)


@AgentServer.custom_action("RemoteContract")
class RemoteContract(CustomAction):
    def run(self, context, argv):
        for case in REMOTE_CONTRACT_CASES:
            print(f"Remote API contract: {case.__name__}", flush=True)
            case(context)
            record_sink_event(f"remote_contract:{case.__name__}")
        return True


@AgentServer.custom_recognition("SlowRec")
class SlowRecognition(CustomRecognition):
    def analyze(
        self,
        context: Context,
        argv: CustomRecognition.AnalyzeArg,
    ) -> CustomRecognition.AnalyzeResult:
        time.sleep(SLOW_REC_SECONDS)
        node_data = context.get_node_data("Entry")
        record_sink_event(f"slow_rec_node_data:{'none' if node_data is None else 'value'}")
        return CustomRecognition.AnalyzeResult(box=(9, 9, 9, 9), detail="slow")


@AgentServer.custom_recognition("MultiRec")
class MultiRecognition(CustomRecognition):
    def analyze(
        self,
        context: Context,
        argv: CustomRecognition.AnalyzeArg,
    ) -> CustomRecognition.AnalyzeResult:
        return CustomRecognition.AnalyzeResult(
            box=(11, 4, 5, 14),
            detail={
                "$all": [
                    {"box": [11, 4, 5, 14], "detail": "first"},
                    {"box": [21, 22, 23, 24], "detail": "second"},
                ]
            },
        )


@AgentServer.custom_recognition("FastRec")
class FastRecognition(CustomRecognition):
    def analyze(
        self,
        context: Context,
        argv: CustomRecognition.AnalyzeArg,
    ) -> CustomRecognition.AnalyzeResult:
        return CustomRecognition.AnalyzeResult(box=FAST_REC_BOX, detail="fast")


# 置位期间，controller 事件回调会在 NestedRec 等 wait 回包时再发起一次反调
nested_probe_armed: bool = False


@AgentServer.custom_recognition("NestedRec")
class NestedRecognition(CustomRecognition):
    def analyze(
        self,
        context: Context,
        argv: CustomRecognition.AnalyzeArg,
    ) -> CustomRecognition.AnalyzeResult:
        global nested_probe_armed
        controller = context.tasker.controller
        nested_probe_armed = True
        try:
            controller.post_click(1, 1).wait()
        finally:
            nested_probe_armed = False
        return CustomRecognition.AnalyzeResult(box=NESTED_REC_BOX, detail="nested")


original_reco = AgentServer._custom_recognition_holder["MyRec"]
original_action = AgentServer._custom_action_holder["MyAct"]
assert not AgentServer.register_custom_recognition("MyRec", MyRecognition())
assert not AgentServer.register_custom_action("MyAct", MyAction())
assert not AgentServer.register_custom_action("MyRec", MyAction())
assert not AgentServer.register_custom_recognition("MyAct", MyRecognition())
assert AgentServer._custom_recognition_holder["MyRec"] is original_reco
assert AgentServer._custom_action_holder["MyAct"] is original_action
assert AgentServer.register_custom_recognition("CaseSensitive", MyRecognition())
assert AgentServer.register_custom_action("casesensitive", MyAction())
assert not AgentServer.register_custom_recognition("", MyRecognition())
assert not AgentServer.register_custom_action("", MyAction())

try:
    AgentServer.custom_recognition("MyAct")(MyRecognition)
    assert False, "duplicate custom decorator should raise RuntimeError"
except RuntimeError as error:
    assert str(error) == "Custom name is already registered: 'MyAct'"

try:
    AgentServer.custom_action("MyRec")(MyAction)
    assert False, "duplicate custom decorator should raise RuntimeError"
except RuntimeError as error:
    assert str(error) == "Custom name is already registered: 'MyRec'"

for custom_decorator in [AgentServer.custom_recognition, AgentServer.custom_action]:
    try:
        custom_decorator("")
        assert False, "empty custom name should raise ValueError"
    except ValueError as error:
        assert str(error) == "Custom name must not be empty"


@AgentServer.custom_action("FailingAction")
class FailingAction(CustomAction):
    def run(self, context, argv):
        return CustomAction.RunResult(success=False)


# ============================================================================
# Event Sink 装饰器方式注册
# ============================================================================


@AgentServer.resource_sink()
class MyResSink(ResourceEventSink):
    def on_raw_notification(self, resource, msg: str, details: dict):
        record_sink_event("resource")
        print(f"[ResourceSink] msg: {msg}")


@AgentServer.controller_sink()
class MyCtrlSink(ControllerEventSink):
    def on_raw_notification(self, controller, msg: str, details: dict):
        global nested_probe_armed
        record_sink_event("controller")
        print(f"[ControllerSink] msg: {msg}")
        if nested_probe_armed:
            nested_probe_armed = False
            record_sink_event(f"nested_sink_connected:{controller.connected}")


@AgentServer.tasker_sink()
class MyTaskerSink(TaskerEventSink):
    def on_raw_notification(self, tasker, msg: str, details: dict):
        record_sink_event("tasker")
        if msg == "Tasker.Task.Failed":
            task_id = details.get("task_id")
            assert task_id is not None, "Tasker.Task.Failed should include task_id"
            record_sink_event(f"tasker_failed:{task_id}")
        print(f"[TaskerSink] msg: {msg}")


@AgentServer.context_sink()
class MyCtxSink(ContextEventSink):
    def on_raw_notification(self, context, msg: str, details: dict):
        record_sink_event("context")
        print(f"[ContextSink] msg: {msg}")


def reset_winsock():
    # Invalidate any ZeroMQ signaler sockets before static destruction,
    # regardless of the DLL unload order on this machine (#1708).
    import ctypes

    ws2 = ctypes.WinDLL("ws2_32")
    while ws2.WSACleanup() == 0:
        pass
    if ws2.WSAStartup(0x0202, ctypes.create_string_buffer(512)) != 0:
        raise RuntimeError("WSAStartup failed")


if __name__ == "__main__":
    main()
