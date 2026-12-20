import os
from pathlib import Path
import subprocess
import tempfile
import time
from typing import Optional
import uuid

from maa.custom_action import CustomAction
from maa.pipeline import JCustomRecognition, JRecognitionType
from maa.tasker import TaskerEventSink
from remote_contract import REMOTE_CONTRACT_CASES


class LocalAction(CustomAction):
    def run(self, context, argv):
        return True


class InertTaskerSink(TaskerEventSink):
    def on_raw_notification(self, tasker, msg: str, details: dict):
        pass


def register_host_tasker_sink(tasker) -> int:
    # 宿主先注册自己的 sink，Agent 转发 sink 在其后，保持与真实宿主一致的顺序
    # The host registers its sink first and the Agent forwarding sink comes after, matching real host registration order
    sink_id = tasker.add_sink(InertTaskerSink())
    assert sink_id is not None, "failed to register host tasker sink"
    return sink_id


SERVER_READY_FILE_ENV = "MAAFW_AGENT_SERVER_READY_FILE"
SINK_REPORT_FILE_ENV = "MAAFW_AGENT_SINK_REPORT_FILE"
CONNECT_TIMEOUT_MS = 5000
PROCESS_TIMEOUT_SECONDS = 10
SLOW_REC_SECONDS = 1.5
FAST_REC_BOX = (1, 2, 3, 4)
NESTED_REC_BOX = (5, 6, 7, 8)
NESTED_REC_TIMEOUT_MS = 5000


def create_marker_path(name: str) -> Path:
    return Path(tempfile.gettempdir()) / f"maafw-{name}-{uuid.uuid4().hex}"


def signal_server_ready() -> None:
    ready_file = os.environ.get(SERVER_READY_FILE_ENV)
    if ready_file:
        Path(ready_file).write_text("ready", encoding="utf-8")


def record_sink_event(sink_type: str) -> None:
    report_file = os.environ.get(SINK_REPORT_FILE_ENV)
    if not report_file:
        return

    with Path(report_file).open("a", encoding="utf-8") as report:
        print(sink_type, file=report, flush=True)


def start_agent_server(
    command: list[str], sink_report_file: Optional[Path] = None
) -> subprocess.Popen:
    ready_file = create_marker_path("agent-ready")
    environment = os.environ.copy()
    environment[SERVER_READY_FILE_ENV] = str(ready_file)
    if sink_report_file:
        environment[SINK_REPORT_FILE_ENV] = str(sink_report_file)

    child_process = subprocess.Popen(command, env=environment)
    deadline = time.monotonic() + PROCESS_TIMEOUT_SECONDS
    try:
        while time.monotonic() < deadline:
            if ready_file.exists():
                return child_process
            if child_process.poll() is not None:
                raise RuntimeError(
                    f"AgentServer exited before readiness with code {child_process.returncode}"
                )
            time.sleep(0.05)

        raise TimeoutError("AgentServer did not become ready in time")
    except Exception:
        stop_agent_server(child_process)
        raise
    finally:
        ready_file.unlink(missing_ok=True)


def stop_agent_server(child_process: subprocess.Popen) -> None:
    if child_process.poll() is not None:
        return

    child_process.terminate()
    try:
        child_process.wait(timeout=PROCESS_TIMEOUT_SECONDS)
    except subprocess.TimeoutExpired:
        child_process.kill()
        child_process.wait(timeout=PROCESS_TIMEOUT_SECONDS)


def connect_agent_server(
    agent,
    command: list[str],
    sink_report_file: Optional[Path] = None,
    max_attempts: int = 3,
) -> subprocess.Popen:
    assert agent.set_timeout(CONNECT_TIMEOUT_MS)
    try:
        for attempt in range(1, max_attempts + 1):
            child_process = start_agent_server(command, sink_report_file)
            try:
                connected = agent.connect()
            except Exception:
                stop_agent_server(child_process)
                raise

            if connected:
                return child_process

            stop_agent_server(child_process)
            print(f"AgentServer connection attempt {attempt}/{max_attempts} failed")
    finally:
        assert agent.set_timeout(-1)

    raise RuntimeError(f"AgentServer connection failed after {max_attempts} attempts")


def assert_sink_events(report_file: Path) -> None:
    expected = {"resource", "controller", "tasker", "context"}
    actual = (
        set(report_file.read_text(encoding="utf-8").splitlines())
        if report_file.exists()
        else set()
    )
    report_file.unlink(missing_ok=True)
    assert expected <= actual, (
        f"missing forwarded sink events: expected {expected}, got {actual}"
    )


def run_custom_recognition(tasker, reco_name: str):
    pipeline_override = {
        "Entry": {"next": "StaleProbe", "timeout": 0},
        "StaleProbe": {"recognition": "Custom", "custom_recognition": reco_name},
    }
    detail = tasker.post_task("Entry", pipeline_override).wait().get()
    if not detail:
        return None
    node = next((n for n in detail.nodes if n.name == "StaleProbe"), None)
    if not node or not node.recognition or not node.recognition.box:
        return None
    box = node.recognition.box
    return (box.x, box.y, box.w, box.h)


MULTI_REC_BOXES = ((11, 4, 5, 14), (21, 22, 23, 24))


def assert_multi_recognition(tasker) -> None:
    # 回调通过 "$all" 返回多个结果，框架保持回调顺序，并按节点 index 选取最终 box
    for index, expected_box in ((-1, MULTI_REC_BOXES[1]), (1, MULTI_REC_BOXES[1]), (0, MULTI_REC_BOXES[0])):
        pipeline_override = {
            "Entry": {"next": "StaleProbe", "timeout": 0},
            "StaleProbe": {
                "recognition": "Custom",
                "custom_recognition": "MultiRec",
                "index": index,
            },
        }
        job = tasker.post_task("Entry", pipeline_override).wait()
        assert job.succeeded, "clearing history in an Agent action must preserve the job's status"
        detail = job.get()
        assert detail, f"pipeline failed for index {index}"
        node = next((n for n in detail.nodes if n.name == "StaleProbe"), None)
        assert node and node.recognition, f"missing recognition detail for index {index}"
        reco = node.recognition
        assert reco.hit, f"should hit for index {index}"
        assert [int(v) for v in reco.box] == list(expected_box), (
            f"wrong best box for index {index}: {reco.box}"
        )
        assert len(reco.all_results) == 2, f"all results for index {index}"
        assert len(reco.filtered_results) == 2, f"filtered results for index {index}"
        assert [
            [int(v) for v in res.box] for res in reco.all_results
        ] == [list(box) for box in MULTI_REC_BOXES], f"wrong order for index {index}"

    # 越界 index 视为无结果
    pipeline_override = {
        "Entry": {"next": "StaleProbe", "timeout": 0},
        "StaleProbe": {
            "recognition": "Custom",
            "custom_recognition": "MultiRec",
            "index": 2,
        },
    }
    detail = tasker.post_task("Entry", pipeline_override).wait().get()
    assert detail, "pipeline failed for out-of-range index"
    assert not any(n.name == "StaleProbe" for n in detail.nodes), (
        "out-of-range index should not hit"
    )

    # post_task 未命中时会一直重试到超时，识别详情不会落库；用 post_recognition
    # 验证框架确实记录了这次未命中，且全部结果仍在，只是没有选中的结果
    reco_detail = tasker.post_recognition(
        JRecognitionType.Custom,
        JCustomRecognition(custom_recognition="MultiRec", index=2),
        tasker.controller.cached_image,
    ).wait().get()
    assert reco_detail and reco_detail.nodes, (
        "out-of-range index should still record the recognition"
    )
    reco = reco_detail.nodes[0].recognition
    assert reco, "out-of-range index should still record the recognition"
    assert not reco.hit, "out-of-range index should not hit"
    assert len(reco.all_results) == 2, f"all results should be kept: {reco.all_results}"
    assert len(reco.filtered_results) == 2, (
        f"filtered results should be kept: {reco.filtered_results}"
    )
    assert reco.best_result is None, f"no result should be selected: {reco.best_result}"


def assert_stale_response_dropped(agent, tasker, report_file: Path) -> None:
    # SlowRec 超时被放弃后，agent 仍会带着旧 context 反调并迟到回包；后续调用必须拿到自己的结果
    assert agent.set_timeout(int(SLOW_REC_SECONDS * 1000 / 3))
    try:
        assert run_custom_recognition(tasker, "SlowRec") is None
    finally:
        assert agent.set_timeout(-1)
    time.sleep(SLOW_REC_SECONDS + 0.5)

    for _ in range(2):
        box = run_custom_recognition(tasker, "FastRec")
        assert box == FAST_REC_BOX, f"got a stale response: {box}"

    records = report_file.read_text(encoding="utf-8").splitlines()
    assert "slow_rec_node_data:none" in records, f"abandoned context should not resolve: {records}"


def assert_nested_response_kept(agent, tasker, report_file: Path) -> None:
    # NestedRec 等 controller wait 回包时，controller 事件回调又发起反调；
    # wait 的回包会先落到内层等待里，必须留给外层而不是丢掉。限时是为了回归时失败而不是卡死
    assert agent.set_timeout(NESTED_REC_TIMEOUT_MS)
    try:
        box = run_custom_recognition(tasker, "NestedRec")
    finally:
        assert agent.set_timeout(-1)
    assert box == NESTED_REC_BOX, f"outer reverse call lost its response: {box}"

    records = report_file.read_text(encoding="utf-8").splitlines()
    assert "nested_sink_connected:True" in records, (
        f"inner reverse call in sink should succeed: {records}"
    )


def run_connected_agent_test(
    agent,
    command: list[str],
    sink_report_file: Path,
    resource,
    tasker,
    pipeline_path: Path,
) -> None:
    child_process = connect_agent_server(agent, command, sink_report_file)
    try:
        assert agent.connected
        assert agent.alive
        assert resource.register_custom_action("AgentContractLocalAction", LocalAction())

        reco_list = agent.custom_recognition_list
        action_list = agent.custom_action_list
        print(f"agent.custom_recognition_list: {reco_list}")
        print(f"agent.custom_action_list: {action_list}")
        assert "MyRec" in reco_list
        assert "MyAct" in action_list

        resource.post_pipeline(pipeline_path).wait()
        pipeline_override = {
            "Entry": {"next": "Rec"},
            "Rec": {
                "recognition": "Custom",
                "custom_recognition": "MyRec",
                "action": "Custom",
                "custom_action": "MyAct",
                "custom_action_param": "哈哈哈(*´▽｀)ノノ",
            },
        }
        detail = tasker.post_task("Entry", pipeline_override).wait().get()
        if not detail:
            raise RuntimeError("pipeline failed")

        print(f"pipeline detail: entry={detail.entry}, status={detail.status}")
        print(f"pipeline nodes count: {len(detail.nodes)}")
        if detail.nodes:
            node = detail.nodes[0]
            print(f"  first node: {node.name}")

            node_detail = tasker.get_node_detail(node.node_id)
            if node_detail:
                print(
                    f"  node_detail: name={node_detail.name}, completed={node_detail.completed}"
                )

            if node.recognition:
                reco_detail = tasker.get_recognition_detail(node.recognition.reco_id)
                if reco_detail:
                    print(
                        f"  reco_detail: name={reco_detail.name}, algorithm={reco_detail.algorithm}"
                    )

            if node.action:
                action_detail = tasker.get_action_detail(node.action.action_id)
                if action_detail:
                    print(
                        f"  action_detail: name={action_detail.name}, success={action_detail.success}"
                    )
                    assert action_detail.success, "custom action should succeed"

        # MyRec 通过 "$all" 返回多个结果，index 为 -1 时最终 box 是第二个结果
        assert "MultiRec" in reco_list
        assert_multi_recognition(tasker)

        contract_job = tasker.post_task(
            "AgentContractEntry",
            {
                "AgentContractEntry": {
                    "action": "Custom",
                    "custom_action": "RemoteContract",
                    "pre_delay": 0,
                    "post_delay": 0,
                }
            },
        ).wait()
        assert contract_job.succeeded, "remote API contract task should succeed"
        # Callback exceptions can be swallowed by ctypes; every case must confirm completion.
        records = set(sink_report_file.read_text(encoding="utf-8").splitlines())
        expected_contracts = {f"remote_contract:{case.__name__}" for case in REMOTE_CONTRACT_CASES}
        assert expected_contracts <= records, f"missing remote API contracts: {expected_contracts - records}"

        assert_stale_response_dropped(agent, tasker, sink_report_file)
        assert_nested_response_kept(agent, tasker, sink_report_file)

        # 回归：宿主等任务真正结束后立即 disconnect，Agent 仍需收到该 task_id 的 Failed 事件
        # Regression: when the host disconnects right after a task finishes, the Agent must still receive the Failed event for that task id
        failed_job = tasker.post_task(
            "AgentContractEntry",
            {
                "AgentContractEntry": {
                    "action": "Custom",
                    "custom_action": "FailingAction",
                    "pre_delay": 0,
                    "post_delay": 0,
                }
            },
        )
        failed_job.wait()
        assert failed_job.failed, "failing custom action should fail the task"
        failed_detail = failed_job.get()
        assert failed_detail is not None, "missing task detail for the failed task"
        failed_task_id = failed_detail.task_id

        assert agent.disconnect()
        assert not agent.connected
        assert not agent.alive
        assert "MyRec" not in resource.custom_recognition_list
        assert "MyAct" not in resource.custom_action_list
        assert "RemoteContract" not in resource.custom_action_list
        assert agent.custom_recognition_list == []
        assert agent.custom_action_list == []
        assert "AgentContractLocalAction" in resource.custom_action_list
        child_process.wait(timeout=PROCESS_TIMEOUT_SECONDS)
        assert child_process.returncode == 0
        records = set(sink_report_file.read_text(encoding="utf-8").splitlines())
        assert f"tasker_failed:{failed_task_id}" in records, (
            f"agent did not receive Tasker.Task.Failed for task {failed_task_id}: {records}"
        )
        assert_sink_events(sink_report_file)
    finally:
        try:
            if agent.connected:
                assert agent.set_timeout(CONNECT_TIMEOUT_MS)
                try:
                    agent.disconnect()
                finally:
                    assert agent.set_timeout(-1)
        finally:
            try:
                stop_agent_server(child_process)
            finally:
                sink_report_file.unlink(missing_ok=True)
                if "AgentContractLocalAction" in resource.custom_action_list:
                    assert resource.unregister_custom_action("AgentContractLocalAction")
