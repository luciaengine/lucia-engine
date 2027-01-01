"""Contract of the loopback-only panel as seen by a browser Web panel."""

import http.client
import json
import threading
import time
import unittest
from unittest.mock import Mock, patch
from pathlib import Path

from version_panel import Panel, serve, connect


class PanelTests(unittest.TestCase):
    def setUp(self):
        self.live = Mock()
        self.live.candidate = None
        self.live.warning = None
        self.live.summary.return_value = dict(active="original", original={"image": "pixels"}, preview=None)
        self.live.recover.return_value = False
        self.build = dict(state="ready", version="a", running=False, checkout="private")
        self.panel = Panel("Try lens", self.live, lambda: self.build, Mock())
        self.server = serve(self.panel, "http://localhost:8112")
        self.host = "127.0.0.1:" + str(self.server.server_port)
        self.headers = {"Origin": "http://" + self.host, "Content-Type": "application/json",
                        "Authorization": "Bearer " + self.server.token}
        threading.Thread(target=self.server.serve_forever, kwargs=dict(poll_interval=.03), daemon=True).start()
        self.addCleanup(self.panel.close)
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)

    def send(self, body=None, url="/session", headers=None, status=200):
        conn = http.client.HTTPConnection(self.host, timeout=3)
        try:
            conn.request("POST" if body else "GET", url, body, {**self.headers, **(headers or {})})
            response = conn.getresponse()
            data = response.read().decode()
            self.assertEqual(status, response.status, data[:140])
            self.assertNotIn(self.server.token, data)
            self.assertEqual(response.getheader("Cache-Control"), "no-store")
            if status == 200 and body is None:
                self.assertIn("http://localhost:8112", response.getheader("Content-Security-Policy"))
                return data
            return json.loads(data)
        finally:
            conn.close()

    def test_assets_and_authorization(self):
        for url in ("/", "/versions.css", "/versions.mjs"):
            self.assertTrue(self.send(url=url))
        self.send(url="/../prepare_engine_change.py", status=404)
        for headers in ({"Origin": "null"}, {"Origin": "http://localhost:8112"}, {"Host": "invalid.test"},
                        {"Authorization": ""}, {"Content-Type": "text/plain"}):
            self.send('{"action":"watch"}', headers=headers, status=403)
        self.send('{"action":"watch","action":"status"}', status=400)
        self.send('{"action":"shutdown","generation":0,"version":"a"}', status=400)
        self.send('{"action":"preview","generation":0,"version":"a","path":"/tmp"}', status=400)
        self.live.preview.assert_not_called()

    def test_refuse_attachment_to_the_app_being_rebuilt(self):
        args = Mock(app=Path("/engine/build/Editor.app"))
        with patch("version_panel.worker.validate", return_value={"checkout": "/engine"}):
            with self.assertRaisesRegex(ValueError, "isolated"):
                connect(args)

    def test_polling_suppresses_duplicate_pixels_and_does_not_query_editor(self):
        first = self.send('{"action":"status"}')
        self.assertNotIn("checkout", first["build"])
        self.assertEqual(first["original"]["image"], "pixels")
        for _ in range(4):
            self.assertNotIn("image", self.send(json.dumps(dict(action="status", images=first["images"])))["original"])
        self.live.summary.assert_called_once()
        self.live.capture.assert_not_called()

    def test_rolling_samples_belong_to_one_build_and_never_delay_status(self):
        started = threading.Event()
        unblock = threading.Event()
        self.build.update(state="building", running=True, buildId="run-1", version=None)
        phase = dict(window=120, framesRecorded=200, fixedFrameRate=False,
                     summary=dict(frameMs=dict(median=16.7, p95=17, p99=21, max=26)), frames=["private"])

        def read(*args, **kwargs):
            started.set()
            unblock.wait(3)
            return phase

        rpc = self.live.original.editor.rpc
        rpc.side_effect = read
        try:
            self.assertNotIn("frameSample", self.send('{"action":"status"}')["build"])
            self.assertTrue(started.wait(1))
            self.send('{"action":"status"}')
            rpc.assert_called_once_with("get_frame_phases", window=120)
        finally:
            unblock.set()
        self.panel.frames.thread.join(1)
        self.assertNotIn("frameSample", self.send('{"action":"status"}')["build"])
        for n in (319, 320):
            phase["framesRecorded"] = n
            self.panel.frames.next_read = 0
            self.send('{"action":"status"}')
            self.panel.frames.thread.join(1)
            build = self.send('{"action":"status"}')["build"]
            self.assertEqual("frameSample" in build, n == 320)
        phase["framesRecorded"] = 440
        phase["summary"]["frameMs"].update(p99=18, max=20)
        self.panel.frames.next_read = 0
        self.send('{"action":"status"}')
        self.panel.frames.thread.join(1)
        self.build.update(state="ready", version="b", buildSeconds=23.45)
        build = self.send('{"action":"status"}')["build"]
        self.assertEqual(build["frameSample"], dict(window=120, median=16.7, p99=18, peak=26, sampled=240))
        self.assertNotIn("buildId", build)
        self.assertEqual(build["buildSeconds"], 23.45)
        self.build.update(state="building", buildId="run-2", version=None)
        self.panel.snapshot["active"] = "preview"
        self.assertNotIn("frameSample", self.send('{"action":"status"}')["build"])
        self.assertEqual(rpc.call_count, 4)

    def test_drops_an_editor_read_that_crosses_the_end_of_a_build(self):
        self.build.update(state="packaging", running=True, buildId="run", version=None)
        def finish(*args, **kwargs):
            self.build.update(state="ready", version="b")
            return dict(window=120, framesRecorded=500, fixedFrameRate=False,
                        summary=dict(frameMs=dict(median=16, p99=21, max=22)))
        self.live.original.editor.rpc.side_effect = finish
        self.send('{"action":"status"}')
        self.panel.frames.thread.join(1)
        self.assertIsNone(self.panel.frames.first)
        self.assertNotIn("frameSample", self.send('{"action":"status"}')["build"])

    def test_browser_only_session_rejects_native_control(self):
        self.panel.snapshot["target"] = "web"
        self.send('{"action":"resume","generation":0,"version":"a"}', status=400)
        self.live.switch.assert_not_called()

    def test_single_operation_and_fresh_version_are_required(self):
        self.send('{"action":"preview","generation":0,"version":"stale"}', status=409)
        waiting = threading.Event()
        self.live.preview.side_effect = lambda v: waiting.wait(2)
        start = '{"action":"preview","generation":0,"version":"a"}'
        try:
            self.assertEqual(self.send(start)["busy"], "preview")
            self.send(start, status=409)
            self.assertEqual(self.send('{"action":"status"}')["busy"], "preview")
        finally:
            waiting.set()
        for _ in range(100):
            if not self.send('{"action":"status"}')["busy"]:
                break
            time.sleep(.01)
        self.send(start, status=409)
        self.live.preview.assert_called_once_with("a")

    def test_rollback_available_if_worker_report_disappears(self):
        def broken():
            raise OSError("Missing report")
        self.panel.read_build = broken
        self.send('{"action":"return","generation":0,"version":"a"}')
        self.panel.close()
        self.live.switch.assert_called_once_with("original")
