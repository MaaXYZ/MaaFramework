"""
AgentClient TCP 端测试

测试范围:
1. AgentClient TCP 模式: 创建、绑定、连接管理、超时设置
2. AgentClient: custom_recognition_list、custom_action_list
3. 与 AgentServer 的完整交互流程 (通过 TCP)
"""

import os
from pathlib import Path
import socket
import sys
import subprocess
import time
from typing import Optional

if len(sys.argv) < 3:
    print("Usage: python agent_tcp_main_test.py <binding_dir> <install_dir>")
    sys.exit(1)

binding_dir = Path(sys.argv[1]).resolve()
install_dir = Path(sys.argv[2]).resolve()

os.environ["MAAFW_BINARY_PATH"] = str(f"{install_dir}/bin")
print(f"binding_dir: {binding_dir}")
print(f"install_dir: {install_dir}")

if str(binding_dir) not in sys.path:
    sys.path.insert(0, str(binding_dir))

from maa.library import Library
from maa.resource import Resource
from maa.controller import DbgController
from maa.tasker import Tasker
from maa.agent_client import AgentClient
from maa.toolkit import Toolkit
from maa.custom_action import CustomAction
from agent_test_utils import (
    CONNECT_TIMEOUT_MS,
    create_marker_path,
    register_host_tasker_sink,
    run_connected_agent_test,
    run_custom_recognition,
    start_agent_server,
    stop_agent_server,
)


class ConflictingAction(CustomAction):
    def run(self, context, argv):
        return True


def start_fault_server(
    mode: str, socket_id: str, marker_file: Optional[Path] = None
) -> subprocess.Popen:
    executable_name = "AgentFaultServer.exe" if sys.platform == "win32" else "AgentFaultServer"
    executable = install_dir / "bin" / executable_name
    command = [str(executable), mode, socket_id]
    if marker_file is not None:
        command.append(str(marker_file))
    child_process = subprocess.Popen(
        command,
        stdout=subprocess.PIPE,
        text=True,
    )
    assert child_process.stdout is not None
    ready_message = child_process.stdout.readline().strip()
    assert ready_message == "ready", f"{mode} server failed before readiness: {ready_message}"
    return child_process


def run_startup_failure_test(
    agent: AgentClient,
    socket_id: str,
    mode: str,
    timeout_ms: int,
):
    child_process = start_fault_server(mode, socket_id)

    try:
        assert agent.set_timeout(timeout_ms)
        started_at = time.monotonic()
        assert not agent.connect(), f"connect should fail in {mode} mode"
        elapsed = time.monotonic() - started_at
        assert elapsed < timeout_ms / 1000 + 2, f"{mode} cleanup should be bounded, took {elapsed:.3f}s"
        child_process.wait(timeout=10)
        assert child_process.returncode == 0, f"{mode} server should receive automatic shutdown"
    finally:
        if child_process.poll() is None:
            child_process.terminate()
            child_process.wait(timeout=10)

    assert agent.set_timeout(-1)


# 与 fault_server.cpp 中的 kFaultRecBox 保持一致
FAULT_REC_BOX = (11, 12, 13, 14)


def run_inactive_response_id_test(agent: AgentClient, socket_id: str, tasker: Tasker):
    # fault server 连接时就为之后的请求编号预发了带毒回包；这些编号当时没人在等，
    # 必须丢弃，否则之后拿到该编号的 FaultRec 请求会直接认领毒包
    child_process = start_fault_server("inactive-response-id", socket_id)

    try:
        assert agent.set_timeout(5000)
        assert agent.connect(), "connect should succeed in inactive-response-id mode"
        box = run_custom_recognition(tasker, "FaultRec")
        assert box == FAULT_REC_BOX, f"claimed a response for an inactive request id: {box}"
        assert agent.disconnect()
        child_process.wait(timeout=10)
        assert child_process.returncode == 0, (
            f"inactive-response-id server exited with {child_process.returncode}"
        )
    finally:
        if child_process.poll() is None:
            child_process.terminate()
            child_process.wait(timeout=10)
        assert agent.set_timeout(-1)


SHUTDOWN_HANDSHAKE_TIMEOUT_SECONDS = 5.0
SHUTDOWN_HANDSHAKE_TIME_LIMIT = 7.0


def run_shutdown_no_response_test(agent: AgentClient, socket_id: str):
    # 对端收到 ShutDownRequest 但不回包：发送与等待响应必须共用同一个截止时间
    # The peer receives ShutDownRequest but never replies: sending and waiting for the response must share one deadline
    marker_file = create_marker_path("shutdown-received")
    child_process = start_fault_server("drop-shutdown-response", socket_id, marker_file)

    try:
        assert agent.set_timeout(CONNECT_TIMEOUT_MS)
        assert agent.connect(), "connect should succeed in drop-shutdown-response mode"
        assert agent.set_timeout(-1)
        started_at = time.monotonic()
        assert agent.disconnect()
        elapsed = time.monotonic() - started_at
        assert marker_file.exists(), "fault server did not receive ShutDownRequest"
        assert SHUTDOWN_HANDSHAKE_TIMEOUT_SECONDS - 1.0 <= elapsed < SHUTDOWN_HANDSHAKE_TIME_LIMIT, (
            f"disconnect handshake should wait for its 5s deadline, took {elapsed:.2f}s"
        )
        assert not agent.connected
    finally:
        marker_file.unlink(missing_ok=True)
        if child_process.poll() is None:
            child_process.terminate()
            child_process.wait(timeout=10)
        assert agent.set_timeout(-1)


def run_shutdown_deadline_test(agent: AgentClient, socket_id: str, mode: str):
    # 对端保持 socket 就绪（持续发消息或只发图像头不发负载），验证 deadline 仍然生效
    # The peer keeps the socket ready (flooding messages or sending an image header without payload);
    # the deadline must still be enforced
    child_process = start_fault_server(mode, socket_id)

    try:
        assert agent.set_timeout(CONNECT_TIMEOUT_MS)
        assert agent.connect(), f"connect should succeed in {mode} mode"
        # 设成大于截止时间的超时，让回归在修复前有界失败而不是无限等待
        # Set a timeout larger than the deadline so the regression fails in bounded time before the fix
        assert agent.set_timeout(8000)
        started_at = time.monotonic()
        assert agent.disconnect()
        elapsed = time.monotonic() - started_at
        assert SHUTDOWN_HANDSHAKE_TIMEOUT_SECONDS - 1.0 <= elapsed < SHUTDOWN_HANDSHAKE_TIME_LIMIT, (
            f"disconnect should return after its 5s deadline in {mode} mode, took {elapsed:.2f}s"
        )
        assert not agent.connected
    finally:
        if child_process.poll() is None:
            child_process.terminate()
            child_process.wait(timeout=10)
        assert agent.set_timeout(-1)


NUMERIC_IDENTIFIER_FLAG = "--numeric-identifier-flow"


def prepare_runtime():
    resource = Resource()
    print(f"resource: {resource}")

    # 加载资源
    resource_load = resource.post_bundle(
        install_dir / "test" / "PipelineSmoking" / "resource"
    ).wait()
    print(f"resource.loaded: {resource.loaded}")

    dbg_controller = DbgController(
        install_dir / "test" / "PipelineSmoking" / "Screenshot",
    )
    print(f"controller: {dbg_controller}")
    dbg_controller.post_connection().wait()

    assert Tasker.set_reco_image_raw(True)
    tasker = Tasker()
    tasker.bind(resource, dbg_controller)
    print(f"tasker: {tasker}")

    if not tasker.inited:
        print("failed to init tasker")
        exit(1)

    return resource, dbg_controller, tasker, resource_load.job_id


def reserve_tcp_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def run_tcp_flow(
    agent: AgentClient,
    socket_id: str,
    *,
    scenario: str,
    test_startup_failures: bool = False,
):
    resource, dbg_controller, tasker, resource_load_id = prepare_runtime()

    print(f"agent ({scenario}): {agent}")

    # 测试 identifier（TCP 模式下应为端口号字符串）
    print(f"agent.identifier: {socket_id}")
    if not socket_id or not socket_id.isdigit():
        print(f"unexpected identifier: {socket_id}, expected a port number string")
        exit(1)
    print(f"TCP port: {socket_id}")

    # 测试 bind
    if not agent.bind(resource):
        print("failed to bind resource")
        exit(1)
    print("agent.bind(resource) succeeded")

    # 测试 register_sink
    register_host_tasker_sink(tasker)
    if not agent.register_sink(resource, dbg_controller, tasker):
        print("failed to register sink")
        exit(1)
    print("agent.register_sink() succeeded")

    if test_startup_failures:
        run_startup_failure_test(agent, socket_id, "protocol-mismatch", 5000)
        run_startup_failure_test(agent, socket_id, "drop-startup-response", 200)
        fault_conflict = ConflictingAction()
        assert resource.register_custom_action("FaultConflict", fault_conflict)
        try:
            run_startup_failure_test(agent, socket_id, "registration-conflict", 5000)
            assert "FaultConflict" in resource.custom_action_list
        finally:
            assert resource.unregister_custom_action("FaultConflict")
        run_inactive_response_id_test(agent, socket_id, tasker)
        run_shutdown_no_response_test(agent, socket_id)
        run_shutdown_deadline_test(agent, socket_id, "flood-during-shutdown")
        run_shutdown_deadline_test(agent, socket_id, "image-header-without-payload")
        run_shutdown_deadline_test(agent, socket_id, "image-encoded-header-without-payload")
        # disconnect 会清掉 sink，后续流程还要校验事件转发
        assert agent.register_sink(resource, dbg_controller, tasker)

    # ============================================================
    # 超时测试
    # ============================================================
    if not agent.set_timeout(0):
        print("failed to set timeout to 0")
        exit(1)
    print("agent.set_timeout(0) succeeded")

    # 尝试连接（应该超时失败，因为还没有 AgentServer）
    if agent.connect():
        print("unexpected: connect should timeout")
        exit(1)
    print("agent.connect() timed out as expected")

    # 恢复正常超时
    if not agent.set_timeout(-1):
        print("failed to set timeout to -1")
        exit(1)
    print("agent.set_timeout(-1) succeeded")

    # ============================================================
    # 启动 AgentServer 子进程 (TCP 模式)
    # ============================================================
    agent_server_command = [
        sys.executable,
        str(Path(__file__).parent / "agent_tcp_child_test.py"),
        str(binding_dir),
        str(install_dir),
        str(resource_load_id),
        socket_id,
    ]
    child_process = start_agent_server(agent_server_command)

    try:
        assert agent.set_timeout(CONNECT_TIMEOUT_MS)
        conflicting_action = ConflictingAction()
        assert resource.register_custom_action("MyAct", conflicting_action)
        assert not agent.connect(), "connect should fail on duplicate custom name"
        assert not agent.connected, "agent should remain disconnected after registration rollback"
        assert "MyAct" in resource.custom_action_list, "existing custom action should be preserved"
        assert "MyRec" not in resource.custom_recognition_list, "agent registrations should be rolled back"
        child_process.wait(timeout=10)
        assert child_process.returncode == 0, "failed connect should stop the server automatically"
    finally:
        assert agent.set_timeout(-1)
        stop_agent_server(child_process)

    assert resource.unregister_custom_action("MyAct")

    sink_report_file = create_marker_path("agent-tcp-sinks")
    run_connected_agent_test(
        agent,
        agent_server_command,
        sink_report_file,
        resource,
        tasker,
        install_dir / "test" / "PipelineSmoking" / "resource" / "pipeline",
    )

    # 验证断开连接后的状态
    print(f"agent.connected after disconnect: {agent.connected}")

    print("\n" + "=" * 50)
    print(f"{scenario} passed!")
    print("=" * 50)


def run_numeric_identifier_flow():
    port = reserve_tcp_port()
    agent = AgentClient(str(port))
    run_tcp_flow(agent, agent.identifier, scenario="numeric identifier flow")


def run_numeric_identifier_flow_with_retry(max_attempts: int = 5):
    script = Path(__file__).resolve()

    for attempt in range(1, max_attempts + 1):
        # AgentClient(identifier) 需要预先选择一个非零空闲端口。
        # 这一步如果刚好与其他进程竞争失败，放到子进程里重试能避免整个测试进程直接失败。
        result = subprocess.run(
            [
                sys.executable,
                str(script),
                str(binding_dir),
                str(install_dir),
                NUMERIC_IDENTIFIER_FLAG,
            ],
            check=False,
        )
        if result.returncode == 0:
            return

        print(f"numeric identifier flow attempt {attempt}/{max_attempts} failed with exit code {result.returncode}")

    raise RuntimeError("numeric identifier flow failed after retries")


def api_test():
    # ============================================================
    # AgentClient TCP API 测试: 显式 create_tcp
    # ============================================================
    agent = AgentClient.create_tcp(0)
    run_tcp_flow(
        agent,
        agent.identifier,
        scenario="create_tcp flow",
        test_startup_failures=True,
    )

    # ============================================================
    # AgentClient TCP API 测试: 纯数字 identifier 自动走 TCP
    # ============================================================
    run_numeric_identifier_flow_with_retry()

    print("\n" + "=" * 50)
    print("All agent TCP tests passed!")
    print("=" * 50)


if __name__ == "__main__":
    print(f"AgentClient (TCP) MaaFw Version: {Library.version()}")

    Toolkit.init_option(install_dir / "bin")

    if len(sys.argv) >= 4 and sys.argv[3] == NUMERIC_IDENTIFIER_FLAG:
        run_numeric_identifier_flow()
        sys.exit(0)

    api_test()
