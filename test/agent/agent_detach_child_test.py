"""
AgentServer detach 后 shut_down 测试（子进程侧）

AgentServer.start_up -> 等主进程连接 -> detach 消息线程 -> shut_down。
detach 使线程对象不可 join，shut_down 仍需等待消息循环真正退出后再关闭 socket/context。

AgentServer shut_down after detach test (child process side)

AgentServer.start_up -> wait for the main process to connect -> detach the message thread -> shut_down.
After detach the thread object is no longer joinable, so shut_down must still wait for the
message loop to exit before closing the socket and context.
"""

import os
from pathlib import Path
import sys
import time

if len(sys.argv) < 5:
    print("Call agent_detach_test.py instead of this file.")
    sys.exit(1)

binding_dir = Path(sys.argv[1]).resolve()
install_dir = Path(sys.argv[2]).resolve()

os.environ["MAAFW_BINARY_PATH"] = str(f"{install_dir}/bin")

if str(binding_dir) not in sys.path:
    sys.path.insert(0, str(binding_dir))

from maa.agent.agent_server import AgentServer
from maa.tasker import Tasker
from maa.library import Library
from agent_test_utils import signal_server_ready

CONNECT_WAIT_TIMEOUT = 10.0
SHUT_DOWN_TIME_LIMIT = 5.0


def main():
    socket_id = sys.argv[3]
    connected_marker = Path(sys.argv[4])

    assert AgentServer.start_up(socket_id)
    signal_server_ready()

    deadline = time.monotonic() + CONNECT_WAIT_TIMEOUT
    while time.monotonic() < deadline and not connected_marker.exists():
        time.sleep(0.05)
    assert connected_marker.exists(), "parent did not connect in time"

    # 让消息线程进入阻塞接收后再 detach
    # Let the message loop enter its blocking receive before detaching
    time.sleep(0.2)

    AgentServer.detach()
    started_at = time.monotonic()
    AgentServer.shut_down()
    elapsed = time.monotonic() - started_at
    print(f"AgentServer.shut_down() after detach returned in {elapsed:.2f}s")

    assert elapsed < SHUT_DOWN_TIME_LIMIT, (
        f"shut_down took {elapsed:.2f}s after detach, expected < {SHUT_DOWN_TIME_LIMIT}s"
    )
    print("detach then shut_down OK")


if __name__ == "__main__":
    print(f"AgentServer (detach) MaaFw Version: {Library.version()}")

    Tasker.set_log_dir(install_dir / "bin" / "debug")

    main()
