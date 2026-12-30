"""
AgentClient 端测试

测试范围:
1. AgentClient: 创建、绑定、连接管理、超时设置
2. AgentClient: custom_recognition_list、custom_action_list
3. 与 AgentServer 的完整交互流程
"""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import uuid

parser = argparse.ArgumentParser(
    description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False
)
parser.add_argument("binding_dir", type=Path)
parser.add_argument("install_dir", type=Path)
parser.add_argument(
    "--exit-with-clients", nargs=2, metavar=("FIRST_ID", "SECOND_ID"), help="Exit with two live IPC clients"
)
args = parser.parse_args()

binding_dir = args.binding_dir.resolve()
install_dir = args.install_dir.resolve()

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
    PROCESS_TIMEOUT_SECONDS,
    create_marker_path,
    register_host_tasker_sink,
    run_connected_agent_test,
    start_agent_server,
    stop_agent_server,
)


class ConflictingAction(CustomAction):
    def run(self, context, argv):
        return True


def ipc_path(identifier: str) -> Path:
    directory = Path("C:/Temp") if sys.platform == "win32" else Path(tempfile.gettempdir())
    return directory / f"maafw-agent-{identifier}.sock"


def exit_with_live_clients(first_id: str, second_id: str) -> None:
    pending = AgentClient(first_id)
    reset = AgentClient(second_id)
    assert reset.bind(Resource())
    assert reset.set_timeout(0)
    assert not reset.connect()
    for client, identifier in ((pending, first_id), (reset, second_id)):
        assert client.identifier == identifier and ipc_path(identifier).exists()
    os._exit(0)  # 模拟宿主直接退出，跳过两个 AgentClient 的析构。


def assert_windows_ipc_cleanup() -> None:
    identifiers = [f"test-{uuid.uuid4().hex}" for _ in range(2)]
    paths = [ipc_path(identifier) for identifier in identifiers]
    command = [sys.executable, __file__, str(binding_dir), str(install_dir)]
    try:
        subprocess.run(
            [*command, "--exit-with-clients", *identifiers],
            check=True,
            timeout=PROCESS_TIMEOUT_SECONDS,
        )
        for path in paths:
            assert not path.exists(), f"leftover IPC socket after client exit: {path}"
    finally:
        for path in paths:
            if path.exists() and path.lstat().st_reparse_tag == 0x80000023:  # IO_REPARSE_TAG_AF_UNIX
                path.unlink(missing_ok=True)

    # 清理应跟随已绑定的文件，原路径可能已被其他文件占用。
    agent = AgentClient()
    path = ipc_path(agent.identifier)
    moved = path.with_suffix(".moved")
    path.rename(moved)
    with path.open("xb") as replacement:
        replacement.write(b"keep")
    try:
        del agent
        assert not moved.exists(), "renamed IPC socket was not cleaned up"
        assert path.read_bytes() == b"keep", "cleanup removed a different file"
    finally:
        path.unlink(missing_ok=True)
        if moved.exists() and moved.lstat().st_reparse_tag == 0x80000023:
            moved.unlink(missing_ok=True)


def api_test():
    child_command = [
        sys.executable,
        str(Path(__file__).with_name("agent_child_test.py")),
        str(binding_dir),
        str(install_dir),
    ]
    register_only = [*child_command, "--register-only"]
    subprocess.run(register_only, check=True, timeout=PROCESS_TIMEOUT_SECONDS)
    if sys.platform == "win32":
        subprocess.run([*register_only, "--reset-winsock"], check=True, timeout=PROCESS_TIMEOUT_SECONDS)

    # ============================================================
    # 创建并初始化 Resource, Controller, Tasker
    # ============================================================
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

    # ============================================================
    # AgentClient API 测试
    # ============================================================
    agent = AgentClient()
    print(f"agent: {agent}")

    # 测试 identifier
    socket_id = agent.identifier
    print(f"agent.identifier: {socket_id}")
    if not socket_id:
        print("failed to get identifier")
        exit(1)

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
    # 启动 AgentServer 子进程
    # ============================================================
    agent_server_command = [*child_command, str(resource_load.job_id), socket_id]

    if sys.platform == "win32" and not socket_id.isdigit():
        assert_windows_ipc_cleanup()
    child_process = start_agent_server(agent_server_command)

    try:
        assert agent.set_timeout(CONNECT_TIMEOUT_MS)
        conflicting_action = ConflictingAction()
        assert resource.register_custom_action("MyAct", conflicting_action)
        assert not agent.connect(), "connect should fail on duplicate custom name"
        assert not agent.connected, "agent should remain disconnected after registration rollback"
        assert "MyAct" in resource.custom_action_list, "existing custom action should be preserved"
        assert "MyRec" not in resource.custom_recognition_list, "agent registrations should be rolled back"
        assert "MultiRec" not in resource.custom_recognition_list, "agent registrations should be rolled back"
        child_process.wait(timeout=10)
        assert child_process.returncode == 0, "failed connect should stop the server automatically"
        if not socket_id.isdigit():
            assert ipc_path(socket_id).exists(), "old server removed the rebound IPC socket"
    finally:
        assert agent.set_timeout(-1)
        stop_agent_server(child_process)

    assert resource.unregister_custom_action("MyAct")

    sink_report_file = create_marker_path("agent-sinks")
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
    print("All agent tests passed!")
    print("=" * 50)


if __name__ == "__main__":
    print(f"AgentClient MaaFw Version: {Library.version()}")

    Toolkit.init_option(install_dir / "bin")

    if args.exit_with_clients:
        exit_with_live_clients(*args.exit_with_clients)

    api_test()
