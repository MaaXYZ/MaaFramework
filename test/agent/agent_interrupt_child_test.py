"""
AgentServer 本地 ShutDown 中断等待测试（子进程侧）

客户端消失（不发 ShutDownRequest）后，宿主本地调用 ShutDown 中断阻塞中的 Join：
start_up → 3 秒后本地 shut_down → join 计时返回

AgentServer local ShutDown intercept test (child process side)

After the client vanishes without a ShutDownRequest, the host calls local ShutDown
to interrupt a blocked Join: start_up -> local shut_down after 3 seconds -> timed Join return
"""

import os
from pathlib import Path
import sys
import threading
import time

if len(sys.argv) < 4:
    print("Call agent_interrupt_main_test.py instead of this file.")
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

# 本地 ShutDown 在连接 3 秒后触发；join 随 poll 的 1 秒粒度检查尽快返回
# Local ShutDown fires 3s after start; Join returns within the 1s poll granularity
LOCAL_SHUTDOWN_DELAY = 3.0
JOIN_TIME_LIMIT = 15.0


def main():
    socket_id = sys.argv[-1]
    assert AgentServer.start_up(socket_id)
    signal_server_ready()

    def local_shutdown():
        time.sleep(LOCAL_SHUTDOWN_DELAY)
        print("calling local AgentServer.shut_down()...")
        AgentServer.shut_down()

    # 非 daemon：join 该线程后再退出，避免解释器关闭时打断半执行的 shut_down
    # Non-daemon: join this thread before exiting so interpreter shutdown does not cut off shut_down
    shutdown_thread = threading.Thread(target=local_shutdown)
    shutdown_thread.start()

    started_at = time.monotonic()
    AgentServer.join()
    elapsed = time.monotonic() - started_at
    print(f"AgentServer.join() returned after {elapsed:.2f}s")

    assert elapsed < JOIN_TIME_LIMIT, (
        f"join took {elapsed:.2f}s, expected < {JOIN_TIME_LIMIT}s "
        f"(interrupted by local shut_down)"
    )
    # 对端静默、无报文、默认无限超时：提前返回意味着循环异常退出，而不是被中断
    # The peer is silent with no message and an infinite default timeout:
    # an early return means the loop exited on error rather than interruption
    assert elapsed >= LOCAL_SHUTDOWN_DELAY, (
        f"join returned in {elapsed:.2f}s, earlier than the {LOCAL_SHUTDOWN_DELAY}s "
        f"local shut_down timer"
    )
    print("interruptible join OK")

    shutdown_thread.join(timeout=10)


if __name__ == "__main__":
    print(f"AgentServer (interrupt) MaaFw Version: {Library.version()}")

    Tasker.set_log_dir(install_dir / "bin" / "debug")

    main()
