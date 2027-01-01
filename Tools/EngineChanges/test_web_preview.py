"""Loopback HTTP contract for an isolated, read-only WebEditor preview."""

import http.client
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch
from urllib.parse import urlsplit

from web_preview import WebPreview

with patch.object(sys, "path", [str(Path(__file__).resolve().parents[1] / "Web"), *sys.path]):
    from test_stage_web_editor import WriteBuild, kRevision, stage


class WebPreviewTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.site = self.root / "site"
        WriteBuild(self.root / "bin")
        self.folder = stage.Stage(self.root / "bin", self.site, kRevision)
        self.wasm = self.folder + "/_framework/App.abc.wasm"
        self.receipt = dict(version="a" * 32, webRoot=str(self.site), baseSha=kRevision)
        self.ready = Mock(return_value=self.receipt)
        self.live = WebPreview("http://127.0.0.1:8080", self.ready)
        self.addCleanup(self.live.close)

    def start(self):
        self.live.preview(self.receipt["version"])
        data = self.live.summary()
        self.assertEqual(data["active"], "original")
        self.assertEqual(data["target"], "web")
        self.assertEqual(data["original"], dict(buildCommit="WebEditor", image=None))
        self.assertEqual(data["preview"]["buildCommit"], kRevision)
        self.assertIsNone(self.live.candidate)
        self.url = urlsplit(data["preview"]["url"])
        self.assertEqual(self.url.hostname, "127.0.0.1")
        self.assertNotEqual(self.url.port, 8080)
        self.assertRegex(self.url.path, r"^/[a-zA-Z0-9_-]{22,}/$")

    def get(self, relative, status=200, method="GET", headers=None):
        connection = http.client.HTTPConnection(self.url.netloc, timeout=3)
        try:
            path = relative if relative.startswith("/") else self.url.path + relative
            connection.request(method, path, headers=headers or {})
            response = connection.getresponse()
            body = response.read()
            self.assertEqual(response.status, status, (relative, body[:100]))
            self.assertFalse(any(k.lower().startswith("access-control-") for k in response.headers))
            self.assertEqual(response.getheader("Cross-Origin-Opener-Policy"), "same-origin")
            self.assertEqual(response.getheader("Cross-Origin-Embedder-Policy"), "require-corp")
            self.assertEqual(response.getheader("Referrer-Policy"), "no-referrer")
            return body, response.headers
        finally:
            connection.close()

    def test_browser_and_wasm_fetch(self):
        self.start()
        self.assertGreaterEqual(self.live.server.request_queue_size, 16, "Allow the threaded runtime startup burst.")
        self.assertEqual(self.get("")[0], (self.site / "index.html").read_bytes())
        self.assertEqual(self.get("index.html", method="HEAD")[0], b"")
        body, headers = self.get(self.wasm + "?v=1", 206, headers={"Range": "bytes=1-3"})
        self.assertEqual(body, b"asm")
        self.assertEqual(headers["Content-Type"], "application/wasm")
        self.assertEqual(headers["Content-Range"], "bytes 1-3/4")
        self.get(self.wasm, 416, headers={"Range": "bytes=999-"})
        js = self.folder + "/_framework/dotnet.js"
        headers = self.get(js)[1]
        self.get(js, 304, headers={"If-None-Match": headers["ETag"]})

    def test_host_token_and_paths(self):
        self.start()
        self.get("", 404, headers={"Host": "localhost:" + str(self.url.port)})
        for path in ("/", "/index.html", "/other/" + self.wasm, self.folder + "/",
                     "../index.html", "%2e%2e/index.html", "index.html/", "revision.txt/..",
                     self.folder + "/_framework/", self.folder + "/../revision.txt"):
            self.get(path, 404)
        for method in ("POST", "OPTIONS", "PUT"):
            self.get("", 501, method=method)

    def test_immutable_assets(self):
        self.start()
        (self.site / "index.html").write_text("new content")
        self.get("", 404)
        extra = self.site / self.folder / "_framework" / "extra"
        extra.write_text("extra")
        self.get(extra.relative_to(self.site).as_posix(), 404)
        wasm = self.site / self.wasm
        wasm.unlink()
        wasm.symlink_to(self.root / "bin" / "_framework/App.abc.wasm")
        self.get(self.wasm, 404, headers={"Range": "bytes=0-1"})

    def test_reject_links_and_mismatched_site(self):
        extra = self.site / self.folder / "_framework" / "extra"
        extra.symlink_to(self.root)
        with self.assertRaises(ValueError):
            self.live.preview(self.receipt["version"])
        extra.unlink()
        os.link(self.site / "index.html", extra)
        with self.assertRaises(ValueError):
            self.live.preview(self.receipt["version"])
        extra.unlink()
        (self.site / "revision.txt").write_text("b" * 40)
        with self.assertRaisesRegex(ValueError, "revision"):
            self.live.preview(self.receipt["version"])

    def test_stale_receipt_or_untrusted_origin(self):
        for origin in ("https://example.com:123", "http://localhost:0", "http://127.0.0.1:8080/path"):
            with self.assertRaises(ValueError):
                WebPreview(origin, self.ready)
        with self.assertRaises(ValueError):
            self.live.preview("stale")
        self.ready.side_effect = [self.receipt, dict(self.receipt, version="b" * 32)]
        with self.assertRaisesRegex(ValueError, "changed"):
            self.live.preview(self.receipt["version"])
        self.assertIsNone(self.live.summary()["preview"])

    def test_discard_stops_server_only(self):
        self.start()
        with self.assertRaises(ValueError):
            self.live.preview(self.receipt["version"])
        with self.assertRaises(ValueError):
            self.live.capture()
        with self.assertRaises(ValueError):
            self.live.switch("preview")
        self.live.discard()
        self.assertIsNone(self.live.summary()["preview"])
        self.assertTrue((self.site / self.wasm).is_file())
        with self.assertRaises(OSError):
            self.get("")
        old_url = self.url
        self.start()
        self.assertNotEqual(self.url.path, old_url.path)
        self.get(old_url.path, 404)
