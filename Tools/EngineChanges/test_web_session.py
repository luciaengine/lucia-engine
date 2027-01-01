"""Both editors have pinned assets and only the paired wrapper can embed them."""

import http.client
from pathlib import Path
import tempfile
import threading
import unittest

from test_web_preview import WriteBuild, kRevision, stage
from web_session import SessionHandler, _Server, mount, serve


class WebSessionTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        source = self.root / "build"
        WriteBuild(source)
        self.site = self.root / "site"
        self.bundle = stage.Stage(source, self.site, kRevision)
        self.entry = self.site / self.bundle / stage.kModule
        self.parent = "http://127.0.0.1:48985"
        self.server = _Server(("127.0.0.1", 0), SessionHandler)
        self.addCleanup(self.server.server_close)

    def start(self):
        self.entry.write_text("const protocol = 'lucia-versions/1';")
        mount(self.server, self.site, "preview", self.parent, "Harbor Live")
        t = threading.Thread(target=self.server.serve_forever, kwargs=dict(poll_interval=.01))
        t.start()
        self.addCleanup(t.join)
        self.addCleanup(self.server.shutdown)

    def request(self, path, host=None):
        client = http.client.HTTPConnection(*self.server.server_address, timeout=3)
        try:
            client.request("GET", path, headers={"Host": host or self.server.host})
            response = client.getresponse()
            return response.status, response.headers, response.read()
        finally:
            client.close()

    def test_only_document_can_embed_and_uses_approved_parent(self):
        self.start()
        path = self.server.prefix
        status, headers, body = self.request(path + "?role=original&parent=other")
        self.assertEqual(status, 200)
        self.assertIn(b'data-role="preview"', body)
        self.assertIn(self.parent.encode(), body)
        self.assertEqual(headers["Content-Security-Policy"], "frame-ancestors " + self.parent)
        self.assertEqual(headers["Cross-Origin-Resource-Policy"], "cross-origin")
        self.assertEqual(headers["Cross-Origin-Embedder-Policy"], "require-corp")
        self.assertNotIn("Access-Control-Allow-Origin", headers)
        status, headers, _ = self.request(path + self.bundle + "/" + stage.kModule)
        self.assertEqual(status, 200)
        self.assertEqual(headers["Cross-Origin-Resource-Policy"], "same-origin")
        self.assertEqual(headers["Content-Security-Policy"], "frame-ancestors 'none'")

    def test_wrong_host_path_replaced_or_missing_document(self):
        self.start()
        path = self.server.prefix
        self.assertEqual(self.request(path, "example.invalid")[0], 404)
        self.assertEqual(self.request("/")[0], 404)
        page = self.site / "index.html"
        page.write_text("<head>replaced")
        self.assertEqual(self.request(path)[0], 404)
        page.unlink()
        self.assertEqual(self.request(path)[0], 404)

    def test_refuse_unsupported_inputs(self):
        with self.assertRaisesRegex(ValueError, "switching support"):
            mount(self.server, self.site, "original", self.parent, "Game")
        with self.assertRaisesRegex(ValueError, "named browser project"):
            serve(self.site, self.site, "../Game")
        with self.assertRaisesRegex(ValueError, "different build"):
            serve(self.site, self.site, "Game")


class FollowBuildTests(unittest.TestCase):
    def setUp(self):
        from unittest.mock import patch
        import background_build as worker
        from web_session import Publications
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name).resolve()
        source = root / "bin"
        WriteBuild(source)
        (source / stage.kModule).write_text("const protocol = 'lucia-versions/1';")
        site = root / "site"
        self.bundle = stage.Stage(source, site, kRevision)
        self.ready = {"version": "2" * 32, "webRoot": str(site)}
        self.status = {"version": self.ready["version"], "state": "ready"}
        for name, result in (("validate", {}), ("status", self.status), ("ready_version", self.ready)):
            p = patch.object(worker, name, return_value=result)
            self.addCleanup(p.stop)
            setattr(self, name + "_mock", p.start())
        self.origin = "http://127.0.0.1:48985"
        self.feed = Publications(object(), self.origin, "Game", dict(bundle="managed-facade000000"))
        self.addCleanup(self.feed.close)

    def test_idle_checks_never_rehash_and_each_window_is_independent(self):
        for _ in range(3):
            self.assertEqual(self.feed.request("a", "check"), self.status)
        self.ready_version_mock.assert_not_called()
        a = self.feed.request("a", "load")
        b = self.feed.request("b", "load")
        self.assertEqual(a["preview"]["bundle"], self.bundle)
        self.assertNotEqual(a["preview"]["url"].split("/")[2], b["preview"]["url"].split("/")[2])
        self.assertEqual(self.feed.request("a", "close"), dict(state="closed"))
        self.assertEqual(list(self.feed.windows), ["b"])
        self.assertEqual(self.ready_version_mock.call_count, 2)

    def test_rejected_receipt_or_replaced_build_cannot_displace_a_live_site(self):
        self.feed.request("a", "load")
        pinned = self.feed.windows["a"]
        self.ready_version_mock.side_effect = ValueError("unapproved")
        self.assertEqual(self.feed.request("a", "load"), dict(state="unavailable"))
        self.ready_version_mock.side_effect = None
        self.status["version"] = "3" * 32
        self.assertEqual(self.feed.request("a", "load"), dict(state="unavailable"))
        self.assertIs(self.feed.windows["a"], pinned)

    def test_follow_route_requires_same_origin_private_path_and_command(self):
        server = _Server(("127.0.0.1", 0), SessionHandler)
        self.addCleanup(server.server_close)
        server.feed = self.feed
        server.host = "127.0.0.1:" + str(server.server_port)
        server.parent_origin = "http://" + server.host
        server.feed_path = "/private/claim"
        server.stopped = False
        t = threading.Thread(target=server.serve_forever, kwargs=dict(poll_interval=.01))
        t.start()
        self.addCleanup(t.join)
        self.addCleanup(server.shutdown)

        def post(origin, action="check", path=server.feed_path):
            client = http.client.HTTPConnection(*server.server_address, timeout=3)
            try:
                client.request("POST", path, headers={"Origin": origin, "X-Lucia-Window": "b" * 32,
                                                      "X-Lucia-Action": action})
                reply = client.getresponse()
                reply.read()
                return reply.status
            finally:
                client.close()

        self.assertEqual(post("http://localhost:48985", "load"), 404)
        self.assertEqual(post(server.parent_origin, "load", "/"), 404)
        self.assertEqual(post(server.parent_origin, "start"), 404)
        self.assertEqual(post(server.parent_origin), 200)
        self.ready_version_mock.assert_not_called()
