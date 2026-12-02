"""Agent-side test controller, also runnable as a controller-only AgentServer."""

from pathlib import Path
import sys
import time
import uuid
import weakref


def register_test_controller():
    from maa.agent.agent_server import AgentServer

    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "python"))
    from recording_controller import RecordingController

    @AgentServer.custom_controller("RecordingDevice")
    class AgentRecordingController(RecordingController):
        def __init__(self):
            super().__init__(raw_size=False)
            self.delay_next_frame = False

        def input_text(self, text):
            self.delay_next_frame = text == "delay-frame"
            return super().input_text(text) and bool(text)

        def screencap(self):
            if self.delay_next_frame:
                self.delay_next_frame = False
                time.sleep(1.5)
                return 255 - self.image
            return super().screencap()

        def get_custom_info(self):
            return {"calls": self.calls}

    assert not AgentServer.register_custom_controller("RecordingDevice", AgentRecordingController())
    assert not AgentServer.register_custom_controller("", AgentRecordingController())


if __name__ == "__main__":
    sys.path.insert(0, sys.argv[1])
    from maa.agent.agent_server import AgentServer
    from agent_test_utils import signal_server_ready

    register_test_controller()
    assert AgentServer.start_up(sys.argv[2])
    signal_server_ready()
    AgentServer.join()
    AgentServer.shut_down()

    # Reusing the same server process must release each session's Python device.
    from recording_controller import RecordingController

    device = RecordingController(raw_size=False)
    ref = weakref.ref(device)
    assert AgentServer.register_custom_controller("RecordingDevice", device)
    del device
    assert AgentServer.start_up(uuid.uuid4().hex)
    AgentServer.shut_down()
    assert ref() is None
