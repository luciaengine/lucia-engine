import contextlib
import functools
import http.server
import socket
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import serve  # noqa: E402


class WebEditorStartupTests(unittest.TestCase):
    def test_waiting_worker_connections_survive_startup(self):
        # The threaded runtime opens its module requests together. Simulate a
        # busy server that has bound the port but has yet to accept the burst.
        with contextlib.ExitStack() as stack:
            server = stack.enter_context(serve.WasmServer(("127.0.0.1", 0), serve.WasmHandler))
            clients = [stack.enter_context(socket.create_connection(server.server_address, timeout=1))
                       for _ in range(16)]
            for client in clients:
                client.sendall(b"GET / HTTP/1.0\r\n\r\n")
            server.socket.settimeout(1)
            for _ in clients:
                connection, _ = server.get_request()
                with connection:
                    self.assertTrue(connection.recv(32))


class ServeHttpRangeTests(unittest.TestCase):
    def setUp(self):
        self.tmpdir = tempfile.TemporaryDirectory()
        self.root = Path(self.tmpdir.name)
        self.payload = bytes(((i * 17 + 5) & 0xFF) for i in range(2048))
        (self.root / "pages.bin").write_bytes(self.payload)

        handler = functools.partial(serve.WasmHandler, directory=str(self.root))
        self.server = serve.WasmServer(("127.0.0.1", 0), handler)
        self.port = self.server.server_address[1]
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join(timeout=5)
        self.tmpdir.cleanup()

    def _get(self, headers=None):
        req = urllib.request.Request(f"http://127.0.0.1:{self.port}/pages.bin", headers=headers or {})
        return urllib.request.urlopen(req, timeout=5)

    def test_full_get_advertises_accept_ranges_and_exposed_headers(self):
        with self._get() as resp:
            self.assertEqual(resp.status, 200)
            self.assertEqual(resp.headers.get("Accept-Ranges"), "bytes")
            self.assertIn("Content-Range", resp.headers.get("Access-Control-Expose-Headers", ""))
            self.assertEqual(resp.read(), self.payload)

    def test_explicit_slice_returns_206_with_exact_content_range(self):
        with self._get({"Range": "bytes=128-319"}) as resp:
            self.assertEqual(resp.status, 206)
            self.assertEqual(resp.headers.get("Content-Range"), "bytes 128-319/2048")
            self.assertEqual(resp.headers.get("Content-Length"), "192")
            self.assertEqual(resp.read(), self.payload[128:320])

    def test_open_ended_and_suffix_ranges_and_clamp(self):
        with self._get({"Range": "bytes=2000-"}) as resp:
            self.assertEqual(resp.status, 206)
            self.assertEqual(resp.headers.get("Content-Range"), "bytes 2000-2047/2048")
            self.assertEqual(resp.read(), self.payload[2000:])

        with self._get({"Range": "bytes=2000-99999"}) as resp:
            self.assertEqual(resp.status, 206)
            self.assertEqual(resp.headers.get("Content-Range"), "bytes 2000-2047/2048")
            self.assertEqual(resp.read(), self.payload[2000:])

        with self._get({"Range": "bytes=-16"}) as resp:
            self.assertEqual(resp.status, 206)
            self.assertEqual(resp.headers.get("Content-Range"), "bytes 2032-2047/2048")
            self.assertEqual(resp.read(), self.payload[-16:])

    def test_out_of_range_returns_416_with_total_size(self):
        with self.assertRaises(urllib.error.HTTPError) as ctx:
            self._get({"Range": "bytes=2048-2063"})
        err = ctx.exception
        try:
            self.assertEqual(err.code, 416)
            self.assertEqual(err.headers.get("Content-Range"), "bytes */2048")
        finally:
            err.close()


if __name__ == "__main__":
    unittest.main()
