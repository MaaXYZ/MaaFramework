"""
AgentServer detach 后 shut_down 测试（主进程侧）

测试范围:
1. AgentClient 连接后保持连接
2. AgentServer 子进程 detach 消息线程后再调用 shut_down，
   shut_down 等待消息循环真正退出后再关闭 socket/context，并正常返回

AgentServer shut_down after detach test (main process side)

Coverage:
1. AgentClient connects and stays connected
2. After the AgentServer child detaches its message thread, shut_down must wait for
   the message loop to exit before closing the socket and context, and return normally
"""

import os
from pathlib import Path
import subprocess
import sys

if len(sys.argv) < 3:
    print("Usage: python agent_detach_test.py <binding_dir> <install_dir>")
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
from agent_test_utils import (
    CONNECT_TIMEOUT_MS,
    create_marker_path,
    start_agent_server,
    stop_agent_server,
)

CHILD_WAIT_TIMEOUT = 30


def api_test():
    resource = Resource()
    agent = AgentClient()
    socket_id = agent.identifier
    if not agent.bind(resource):
        print("failed to bind resource")
        exit(1)

    connected_marker = create_marker_path("agent-detach-connected")
    child_process = start_agent_server(
        [
            sys.executable,
            str(Path(__file__).parent / "agent_detach_child_test.py"),
            str(binding_dir),
            str(install_dir),
            socket_id,
            str(connected_marker),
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

        connected_marker.write_text("connected", encoding="utf-8")

        try:
            child_process.wait(timeout=CHILD_WAIT_TIMEOUT)
        except subprocess.TimeoutExpired:
            print(
                f"child process still alive after {CHILD_WAIT_TIMEOUT}s, "
                "detach + shut_down hung"
            )
            exit(1)

        if child_process.returncode != 0:
            print(f"agent child process exited with {child_process.returncode}")
            exit(1)
        print("agent child process exited gracefully (detach + shut_down verified)")
    finally:
        connected_marker.unlink(missing_ok=True)
        stop_agent_server(child_process)


if __name__ == "__main__":
    print(f"AgentClient (detach) MaaFw Version: {Library.version()}")

    Toolkit.init_option(install_dir / "bin")

    api_test()
