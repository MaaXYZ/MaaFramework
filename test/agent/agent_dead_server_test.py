"""
AgentClient 对端已死时的 disconnect 测试

测试范围:
1. 连接建立后杀死 AgentServer 子进程，模拟 agent 进程崩溃
2. AgentClient.disconnect 直接尝试关闭握手，发送与等待响应共享截止时间，
   对端已死时在有界时间内返回

AgentClient disconnect test when the peer is dead

Coverage:
1. Kill AgentServer after connect to simulate an agent crash
2. AgentClient.disconnect attempts the shutdown handshake directly with one shared
   deadline for sending and waiting, returning in bounded time when the peer is dead
"""

import os
from pathlib import Path
import subprocess
import sys
import time

if len(sys.argv) < 3:
    print("Usage: python agent_dead_server_test.py <binding_dir> <install_dir>")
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
from agent_test_utils import connect_agent_server, stop_agent_server

# 关闭握手的 5s 截止时间 + 余量 / 5s handshake deadline plus margin
DISCONNECT_TIME_LIMIT = 7.0


def api_test():
    resource = Resource()
    resource_load = resource.post_bundle(
        install_dir / "test" / "PipelineSmoking" / "resource"
    ).wait()
    if not resource.loaded:
        print("failed to load resource")
        exit(1)

    dbg_controller = DbgController(
        install_dir / "test" / "PipelineSmoking" / "Screenshot",
    )
    dbg_controller.post_connection().wait()

    tasker = Tasker()
    tasker.bind(resource, dbg_controller)
    if not tasker.inited:
        print("failed to init tasker")
        exit(1)

    agent = AgentClient()
    socket_id = agent.identifier
    if not agent.bind(resource):
        print("failed to bind resource")
        exit(1)
    if not agent.register_sink(resource, dbg_controller, tasker):
        print("failed to register sink")
        exit(1)

    child_process = connect_agent_server(
        agent,
        [
            sys.executable,
            str(Path(__file__).parent / "agent_child_test.py"),
            str(binding_dir),
            str(install_dir),
            str(resource_load.job_id),
            socket_id,
        ],
    )

    try:
        assert agent.set_timeout(-1)
        child_process.kill()
        child_process.wait(timeout=10)
        time.sleep(1)  # 给 ZMQ 时间感知对端消失 / Give ZMQ time to notice the peer is gone
        print("agent server killed, calling disconnect()...")

        started_at = time.monotonic()
        if not agent.disconnect():
            print("failed to disconnect")
            exit(1)
        elapsed = time.monotonic() - started_at
        print(f"agent.disconnect() returned in {elapsed:.2f}s")

        assert elapsed < DISCONNECT_TIME_LIMIT, (
            f"disconnect took {elapsed:.2f}s on dead server, "
            f"expected < {DISCONNECT_TIME_LIMIT}s"
        )
        assert not agent.connected
        print("disconnect on dead server is bounded, test passed")
    finally:
        stop_agent_server(child_process)


if __name__ == "__main__":
    print(f"AgentClient (dead server) MaaFw Version: {Library.version()}")

    Toolkit.init_option(install_dir / "bin")

    api_test()
