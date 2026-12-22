"""
AgentServer 本地 ShutDown 中断等待测试（主进程侧）

测试范围:
1. AgentClient 连接后直接退出（不发 ShutDownRequest），模拟客户端进程消失
2. AgentServer 侧（子进程）在本地 ShutDown 兜底下，阻塞中的 Join 应在有限时间内返回

AgentServer local ShutDown interrupt test (main process side)

Coverage:
1. The AgentClient exits without a ShutDownRequest, simulating a vanished client process
2. The AgentServer side (child process) must return from a blocked Join in bounded time
   when local ShutDown interrupts the wait
"""

import gc
import os
from pathlib import Path
import subprocess
import sys
import time

if len(sys.argv) < 3:
    print("Usage: python agent_interrupt_main_test.py <binding_dir> <install_dir>")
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
from maa.agent_client import AgentClient
from maa.toolkit import Toolkit
from agent_test_utils import CONNECT_TIMEOUT_MS, start_agent_server, stop_agent_server

# 子进程内部断言 join < 15s（3s 定时 + 1s poll 粒度 + 慢机余量）
# The child asserts join < 15s (3s timer + 1s poll granularity + slow-runner margin)
CHILD_WAIT_TIMEOUT = 60


def api_test():
    resource = Resource()
    resource.post_bundle(
        install_dir / "test" / "PipelineSmoking" / "resource"
    ).wait()
    if not resource.loaded:
        print("failed to load resource")
        exit(1)

    agent = AgentClient()
    socket_id = agent.identifier
    if not agent.bind(resource):
        print("failed to bind resource")
        exit(1)

    child_process = start_agent_server(
        [
            sys.executable,
            str(Path(__file__).parent / "agent_interrupt_child_test.py"),
            str(binding_dir),
            str(install_dir),
            socket_id,
        ]
    )

    try:
        assert agent.set_timeout(CONNECT_TIMEOUT_MS)
        try:
            if not agent.connect():
                print("failed to connect to agent server")
                exit(1)
        finally:
            assert agent.set_timeout(-1)
        print("agent.connect() succeeded")

        # 销毁客户端对象以关闭 socket（不发送 ShutDownRequest），模拟客户端消失
        # Destroy the client object to close its socket without sending ShutDownRequest, simulating a vanished client
        del agent
        gc.collect()
        print("client socket closed WITHOUT disconnect (simulating client vanishing)")
        try:
            child_process.wait(timeout=CHILD_WAIT_TIMEOUT)
        except subprocess.TimeoutExpired:
            print(f"child process still alive after {CHILD_WAIT_TIMEOUT}s, join hung")
            exit(1)

        if child_process.returncode != 0:
            print(f"agent child process exited with {child_process.returncode}")
            exit(1)
        print("agent child process exited gracefully (interruptible join verified)")
    finally:
        stop_agent_server(child_process)


if __name__ == "__main__":
    print(f"AgentClient (interrupt) MaaFw Version: {Library.version()}")

    Toolkit.init_option(install_dir / "bin")

    api_test()
