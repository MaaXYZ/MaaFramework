import http.server
import json
import os
import socket
import tempfile
import threading
import time
import unittest
from http import HTTPStatus
from pathlib import Path

from maa.controller import BrowserController
from maa.define import BrowserConnection
from maa.define import MaaBrowserConnectionModeEnum as Mode
from maa.define import MaaBrowserInputMethodEnum as Input
from maa.toolkit import BrowserPage, Toolkit
from websockets.frames import OP_TEXT, Frame
from websockets.sync.client import connect as ws_connect
from websockets.sync.server import ServerConnection, serve


class TimedConnection(ServerConnection):
    def process_event(self, event):
        # Timestamp on the reader thread, before the request waits in the handler's queue.
        if isinstance(event, Frame) and event.opcode == OP_TEXT:
            self.request_time = time.perf_counter()
        super().process_event(event)


class BrowserControllerTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.connection = BrowserConnection(user_data_dir=directory.name)
        self.port_file = Path(directory.name, "DevToolsActivePort")
        self.requests = []
        self.paths = []
        self.targets = [
            {"type": "page", "targetId": "other", "url": "https://example.org/"},
            {"type": "page", "targetId": "chosen", "url": "https://example.org/play", "title": "游戏"},
            {"type": "page", "targetId": "internal", "url": "chrome://settings"},
            {"type": "worker", "targetId": "worker", "url": "https://example.org/worker"},
        ]
        self.detach = False
        self.hidden = False
        self.static_page = False
        self.ratio = 2

    def start_server(self, process_request=None):
        server = serve(
            self.handle, "127.0.0.1", 0, close_timeout=2, process_request=process_request,
            create_connection=TimedConnection if self.static_page else None,
        )
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 5)
        self.addCleanup(server.shutdown)
        port = server.socket.getsockname()[1]
        self.port_file.write_bytes(f"{port}\r\n/devtools/browser/abc-def".encode())
        return port

    def http_server(self, handler):
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
        self.addCleanup(server.server_close)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(thread.join, 5)
        self.addCleanup(server.shutdown)
        return f"http://127.0.0.1:{server.server_port}"

    def handle(self, socket):
        self.paths.append(socket.request.path)
        for message in socket:
            req = json.loads(message)
            self.requests.append(req)
            method = req["method"]
            result = {}
            if method == "Target.getTargets":
                result = {"targetInfos": self.targets}
            elif method == "Target.getTargetInfo":
                target = next((t for t in self.targets if t["targetId"] == req["params"]["targetId"]), None)
                if target:
                    result = {"targetInfo": target}
            elif method == "Target.attachToTarget":
                result = {"sessionId": "selected"}
            elif method == "Runtime.evaluate":
                result = {"result": {"type": "object", "value": {"ratio": self.ratio, "hidden": self.hidden}}}
            elif method == "Page.captureScreenshot":
                if self.static_page:
                    self.screenshot_requested = socket.request_time
                # 8 by 6 pixels, RGB #f08040.
                result = {"data": "iVBORw0KGgoAAAANSUhEUgAAAAgAAAAGCAIAAABxZ0isAAAAEUlEQVR4nGP40OCAFTEMpAQA3e9RAVRKgsUAAAAASUVORK5CYII="}
            if self.detach:
                socket.send(json.dumps({"method": "Target.detachedFromTarget", "params": {"sessionId": "selected"}}))
                return
            if method.startswith("Target."):
                socket.send(json.dumps({"method": "Target.targetInfoChanged", "params": {}}))
            else:
                socket.send(json.dumps({"id": req["id"], "sessionId": "unrelated", "error": {"code": -1}}))
            reply = {"id": req["id"], "result": result}
            if "sessionId" in req:
                reply["sessionId"] = req["sessionId"]
            if method == "Page.startScreencast":
                self.screencast_started = time.perf_counter()
            socket.send(json.dumps(reply))
            if method == "Page.startScreencast":
                socket.send(json.dumps({"method": "Page.screencastFrame", "sessionId": "unrelated"}))
                if not self.static_page:
                    socket.send(json.dumps({"method": "Page.screencastFrame", "sessionId": "selected"}))

    def test_invalid_config_and_port_file(self):
        for mode in Mode:
            with self.subTest(mode=mode), self.assertRaises(RuntimeError):
                BrowserController(connection=BrowserConnection(mode))
        for connection in (BrowserConnection(99), BrowserConnection(user_data_dir=1), BrowserConnection(endpoint="http://localhost")):
            with self.subTest(connection=connection), self.assertRaises((RuntimeError, ValueError)):
                BrowserController("chosen", connection)
        with self.assertRaises(ValueError):
            BrowserController("chosen", input_method=99)
        with self.assertRaises(ValueError):
            BrowserController("chosen\0other")
        with self.assertRaises(ValueError):
            Toolkit.find_browser_pages(BrowserConnection(user_data_dir="bad\0dir"))
        for data in (b"", b"65536\n/devtools/browser/abc", b"1\n/devtools/page/abc", b"1\n/devtools/browser/abc?x=1"):
            self.port_file.write_bytes(data)
            with self.assertRaises(RuntimeError):
                Toolkit.find_browser_pages(self.connection)

    def test_mode_options(self):
        url = "https://example.org/play"
        for invalid in (
            {"url": "file:///index.html"},
            {"url": url, "width": 640},
            {"url": url, "width": 1.5, "height": 720},
            {"url": url, "width": 640, "height": 0},
            {"url": url, "headless": "true"},
            {"url": url, "executable": False},
            {"url": url, "endpoint": "http://localhost:9222"},
        ):
            with self.subTest(config=invalid), self.assertRaises((RuntimeError, ValueError)):
                BrowserController(connection=BrowserConnection(Mode.Launch, **invalid))
        with self.assertRaises(RuntimeError):
            BrowserController("other", BrowserConnection(Mode.Launch, url=url))
        for endpoint in (
            "ws://127.0.0.1:9222/devtools/browser/",
            "ws://127.0.0.1:9222/devtools/page/id",
            "http://127.0.0.1:65536",
            "http://127.0.0.1:9222/json/list",
            "http://user@localhost:9222/",
            "file:///tmp",
        ):
            with self.subTest(endpoint=endpoint), self.assertRaises(RuntimeError):
                BrowserController("chosen", BrowserConnection(Mode.Endpoint, endpoint=endpoint))
        connection = BrowserConnection(Mode.Launch, url=url, executable=str(self.port_file.parent / "missing"))
        with self.assertRaises(RuntimeError):
            Toolkit.find_browser_pages(connection)
        ctrl = BrowserController(connection=connection)
        self.assertEqual(ctrl.info["mode"], "Launch")
        self.assertTrue(ctrl.post_connection().wait().failed)
        self.assertFalse(ctrl.connected)

    def test_ws_endpoint(self):
        port = self.start_server()
        connection = BrowserConnection(Mode.Endpoint, endpoint=f"ws://127.0.0.1:{port}/devtools/browser/abc-def")
        pages = Toolkit.find_browser_pages(connection)
        self.assertEqual(len(pages), 2)
        ctrl = BrowserController(pages[1].target_id, connection)
        self.assertEqual(ctrl.info["mode"], "Endpoint")
        self.assertNotIn("abc-def", str(ctrl.info))
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertTrue(ctrl.post_screencap().wait().succeeded)
        self.assertEqual(self.paths, ["/devtools/browser/abc-def"] * 2)
        del ctrl
        self.assertFalse(any(req["method"] == "Browser.close" for req in self.requests))

    def test_http_endpoint(self):
        paths = []
        advertised = "ws://127.0.0.1:1/devtools/browser/abc-def"

        def handle_request(connection, request):
            if request.path == "/json/version":
                paths.append(request.path)
                return connection.respond(HTTPStatus.OK, json.dumps({"webSocketDebuggerUrl": advertised}))
            return None

        # A port forward can advertise a different authority. Keep the configured one.
        port = self.start_server(handle_request)
        self.port_file.unlink()
        ctrl = BrowserController("chosen", BrowserConnection(Mode.Endpoint, endpoint=f"http://127.0.0.1:{port}"))
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.detach = True
        self.assertTrue(ctrl.post_input_text("test").wait().failed)
        self.detach = False
        advertised = "ws://127.0.0.1:1/devtools/browser/123"
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertEqual(self.paths, ["/devtools/browser/abc-def", "/devtools/browser/123"])
        self.detach = True
        self.assertTrue(ctrl.post_input_text("test").wait().failed)
        self.detach = False
        advertised = "ws://127.0.0.1:1/devtools/page/bad"
        self.assertTrue(ctrl.post_connection().wait().failed)
        self.assertEqual(paths, ["/json/version"] * 3)
        self.assertEqual(len(self.paths), 2)

    def cdp_call(self, method, params=None):
        lines = self.port_file.read_text().splitlines()
        url = f"ws://127.0.0.1:{int(lines[0])}{lines[1]}"
        with ws_connect(url, open_timeout=5, close_timeout=2) as ws:
            ws.send(json.dumps({"id": 1, "method": method, "params": params or {}}))
            while True:
                msg = json.loads(ws.recv(timeout=5))
                if msg.get("id") == 1:
                    return msg.get("result")

    def wait_port_closed(self, port, timeout=10.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            with socket.socket() as sock:
                sock.settimeout(0.5)
                if sock.connect_ex(("127.0.0.1", port)) != 0:
                    return True
            time.sleep(0.05)
        return False

    @unittest.skipUnless(os.getenv("MAA_TEST_CHROME"), "Set MAA_TEST_CHROME to run a local Chrome")
    def test_launch_chrome(self):
        ready = threading.Event()
        clicked = threading.Event()

        class Page(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200)
                self.end_headers()
                if self.path == "/ready":
                    ready.set()
                elif self.path == "/clicked":
                    clicked.set()
                else:
                    self.wfile.write(b"<script>onclick=()=>fetch('/clicked');fetch('/ready')</script>")

            def log_message(self, *args):
                pass

        url = self.http_server(Page) + "/"
        connection = BrowserConnection(
            Mode.Launch, user_data_dir=self.connection.user_data_dir, executable=os.environ["MAA_TEST_CHROME"],
            url=url, width=960, height=640, headless=True,
        )
        ctrl = BrowserController(connection=connection)
        self.assertFalse(self.port_file.exists())
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertTrue(ready.wait(5))
        target = ctrl.uuid
        targets = self.cdp_call("Target.getTargets")["targetInfos"]
        page_targets = [t for t in targets if t.get("type") == "page" and not t.get("subtype")]
        self.assertEqual([t["targetId"] for t in page_targets], [target])
        pages = Toolkit.find_browser_pages(self.connection)
        self.assertIn(target, [page.target_id for page in pages])
        self.assertTrue(ctrl.set_screenshot_use_raw_size(True))
        self.assertEqual(ctrl.post_screencap().wait().get().shape, (640, 960, 3))
        self.assertTrue(ctrl.post_click(250, 200).wait().succeeded)
        self.assertTrue(clicked.wait(5))
        self.assertTrue(ctrl.post_inactive().wait().succeeded)
        self.assertTrue(ctrl.connected)
        self.assertEqual(ctrl.uuid, target)
        self.assertEqual(ctrl.post_screencap().wait().get().shape, (640, 960, 3))
        port = int(self.port_file.read_text().splitlines()[0])
        del ctrl
        self.assertTrue(self.wait_port_closed(port))

    @unittest.skipUnless(os.getenv("MAA_TEST_CHROME"), "Set MAA_TEST_CHROME to run a local Chrome")
    def test_launch_chrome_window_close_and_reconnect(self):
        class Page(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b"<html><body>ok</body></html>")

            def log_message(self, *args):
                pass

        url = self.http_server(Page) + "/"
        connection = BrowserConnection(
            Mode.Launch, user_data_dir=self.connection.user_data_dir, executable=os.environ["MAA_TEST_CHROME"],
            url=url, width=640, height=480, headless=True,
        )

        # Closing the last window/page should let Chrome exit so a new controller can reuse the profile.
        ctrl1 = BrowserController(connection=connection)
        self.assertTrue(ctrl1.post_connection().wait().succeeded)
        port1 = int(self.port_file.read_text().splitlines()[0])
        self.cdp_call("Target.closeTarget", {"targetId": ctrl1.uuid})
        self.assertTrue(self.wait_port_closed(port1))
        self.assertFalse(ctrl1.connected)

        ctrl2 = BrowserController(connection=connection)
        self.assertTrue(ctrl2.post_connection().wait().succeeded)
        self.assertTrue(ctrl2.connected)
        port2 = int(self.port_file.read_text().splitlines()[0])
        del ctrl2
        del ctrl1
        self.assertTrue(self.wait_port_closed(port2))

        # Reconnecting the same controller after its page is closed:
        # 1) while another tab keeps Chrome alive, 2) after all tabs close and Chrome exits.
        ctrl = BrowserController(connection=connection)
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        port3 = int(self.port_file.read_text().splitlines()[0])
        first_target = ctrl.uuid
        other_target = self.cdp_call("Target.createTarget", {"url": url})["targetId"]
        self.cdp_call("Target.closeTarget", {"targetId": first_target})
        deadline = time.monotonic() + 5
        while ctrl.connected and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertFalse(ctrl.connected)
        time.sleep(0.3)
        targets = self.cdp_call("Target.getTargets")["targetInfos"]
        self.assertIn(other_target, [t["targetId"] for t in targets])

        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertTrue(ctrl.connected)
        self.assertNotEqual(ctrl.uuid, first_target)
        targets = self.cdp_call("Target.getTargets")["targetInfos"]
        self.assertIn(other_target, [t["targetId"] for t in targets])

        self.cdp_call("Target.closeTarget", {"targetId": other_target})
        self.cdp_call("Target.closeTarget", {"targetId": ctrl.uuid})
        self.assertTrue(self.wait_port_closed(port3))

        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertTrue(ctrl.connected)
        port4 = int(self.port_file.read_text().splitlines()[0])
        del ctrl
        self.assertTrue(self.wait_port_closed(port4))

    def test_empty_page_list(self):
        self.start_server()
        self.targets = [
            {"type": "page", "subtype": "prerender", "targetId": "hidden", "url": "https://example.org/"},
            {"type": "page", "targetId": "bad\0id", "url": "https://example.org/"},
        ]
        self.assertEqual(Toolkit.find_browser_pages(self.connection), [])

    def test_no_implicit_selection_or_fallback(self):
        self.start_server()
        pages = Toolkit.find_browser_pages(self.connection)
        self.targets.pop(1)
        for target in ("worker", "internal", "missing", pages[1].target_id):
            ctrl = BrowserController(target, self.connection)
            self.assertTrue(ctrl.post_connection().wait().failed)
            self.assertFalse(ctrl.connected)
        self.assertEqual([req["method"] for req in self.requests], ["Target.getTargets"] + ["Target.getTargetInfo"] * 4)

    def test_selection_capture_and_input(self):
        self.start_server()
        pages = Toolkit.find_browser_pages(self.connection)
        self.assertEqual(pages, [
            BrowserPage("other", "", "https://example.org/"),
            BrowserPage("chosen", "游戏", "https://example.org/play"),
        ])
        self.assertEqual([r["method"] for r in self.requests], ["Target.getTargets"])
        ctrl = BrowserController(pages[1].target_id, self.connection)
        self.assertFalse(ctrl.connected)
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertEqual(self.paths, ["/devtools/browser/abc-def"] * 2)
        self.assertEqual(self.requests[-1]["params"], {"targetId": "chosen", "flatten": True})
        self.assertEqual(ctrl.uuid, "chosen")
        self.assertNotIn("example.org", str(ctrl.info))

        ctrl.set_screenshot_use_raw_size(True)
        image = ctrl.post_screencap().wait().get()
        self.assertEqual(image.shape, (6, 8, 3))
        self.assertEqual(image[0, 0].tolist(), [64, 128, 240])
        self.assertEqual(self.requests[-1]["params"], {"format": "png", "fromSurface": True, "captureBeyondViewport": False})
        self.assertTrue(ctrl.post_click(6, 4).wait().succeeded)
        down, up = [req["params"] for req in self.requests[-2:]]
        self.assertEqual((down["type"], down["x"], down["y"], down["buttons"]), ("mousePressed", 3, 2, 1))
        self.assertEqual((up["type"], up["buttons"]), ("mouseReleased", 0))
        self.assertTrue(ctrl.post_scroll(10, -120).wait().succeeded)
        self.assertEqual(self.requests[-1]["params"]["deltaY"], 120)
        self.assertTrue(ctrl.post_click_key(65).wait().succeeded)
        self.assertEqual(self.requests[-2]["params"]["code"], "KeyA")
        self.assertEqual(self.requests[-1]["params"]["type"], "keyUp")
        self.assertTrue(ctrl.post_input_text("输入").wait().succeeded)
        self.assertEqual(self.requests[-1]["params"]["text"], "输入")
        self.assertTrue(all(r.get("sessionId") == "selected" for r in self.requests if not r["method"].startswith("Target.")))
        self.assertTrue(ctrl.post_inactive().wait().succeeded)
        self.assertTrue(ctrl.connected)
        self.assertTrue(ctrl.post_screencap().wait().succeeded)
        self.assertEqual(len(self.paths), 2)
        self.assertTrue(ctrl.post_click(6, 4).wait().succeeded)
        self.assertEqual(self.requests[-2]["params"]["x"], 3)

    def test_failed_scale_initialization_does_not_send_input(self):
        self.start_server()
        for method in (Input.Mouse, Input.Touch):
            with self.subTest(method=method):
                ctrl = BrowserController("chosen", self.connection, method)
                self.assertTrue(ctrl.post_connection().wait().succeeded)
                self.assertTrue(ctrl.set_screenshot_use_raw_size(True))
                self.ratio = 0
                self.requests.clear()
                self.assertTrue(ctrl.post_click(6, 4).wait().failed)
                self.assertTrue(ctrl.post_swipe(6, 4, 2, 2, 10).wait().failed)
                self.assertTrue(ctrl.post_scroll(0, 120).wait().failed)
                self.assertFalse(any(req["method"].startswith("Input.") for req in self.requests))

                self.ratio = 2
                self.assertTrue(ctrl.post_click(0, 0).wait().succeeded)

    def test_background_capture(self):
        self.check_background_capture()

    def test_static_background_capture(self):
        self.static_page = True
        self.check_background_capture()
        # Only CdpClient's 100 ms fallback should release a capture on a static page.
        self.assertGreaterEqual(self.screenshot_requested - self.screencast_started, 0.1)

    def check_background_capture(self):
        self.start_server()
        self.hidden = True
        ctrl = BrowserController("chosen", self.connection)
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertTrue(ctrl.post_screencap().wait().succeeded)
        start = next(r for r in self.requests if r["method"] == "Page.startScreencast")
        self.assertEqual(start["params"], {"maxWidth": 2, "maxHeight": 2})
        self.assertEqual(
            [r["method"] for r in self.requests if r["method"].startswith("Page.")],
            ["Page.startScreencast", "Page.captureScreenshot", "Page.stopScreencast"],
        )

    def test_independent_contacts_and_detach(self):
        self.start_server()
        ctrl = BrowserController("chosen", self.connection, Input.Touch)
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        ctrl.set_screenshot_use_raw_size(True)
        self.assertTrue(ctrl.post_touch_down(2, 2, 0).wait().succeeded)
        self.assertTrue(ctrl.post_touch_down(4, 4, 1).wait().succeeded)
        self.assertTrue(ctrl.post_touch_up(0).wait().succeeded)
        self.assertTrue(ctrl.post_touch_move(6, 4, 1).wait().succeeded)
        self.assertTrue(ctrl.post_touch_up(1).wait().succeeded)
        self.assertEqual(self.requests[-1]["params"]["touchPoints"], [{"x": 3, "y": 2, "id": 1}])
        self.detach = True
        self.assertTrue(ctrl.post_input_text("test").wait().failed)
        self.assertFalse(ctrl.connected)
        self.assertTrue(ctrl.post_screencap().wait().failed)
        self.assertEqual(len(self.paths), 1)
        self.detach = False
        ctrl = BrowserController("other", self.connection, Input.Touch)
        self.assertTrue(ctrl.post_connection().wait().succeeded)
        self.assertEqual(ctrl.uuid, "other")
