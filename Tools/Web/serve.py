#!/usr/bin/env python3
"""Static file server for wasm builds.

Sends the cross-origin-isolation headers a threaded (SharedArrayBuffer) build
requires, the correct wasm MIME type, and cache headers that let workers reuse
fingerprinted framework modules while a rebuild refreshes the editor.

    python3 Tools/Web/serve.py --root build/wasm-debug/bin --port 8080
"""

import argparse
import http.server
import os
import re
from urllib.parse import urlsplit


class WasmServer(http.server.ThreadingHTTPServer):
    # The editor and its workers request the managed runtime together. A small
    # listen queue can reset those connections before the server accepts them.
    request_queue_size = max(128, http.server.ThreadingHTTPServer.request_queue_size)


class WasmHandler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".wasm": "application/wasm",
        ".js": "text/javascript",
        ".mjs": "text/javascript",
    }

    @staticmethod
    def parse_byte_range(header: str, total_size: int):
        """Parse a single RFC 9110 bytes= Range header.

        Returns (start, end) inclusive, "unsatisfiable" for out-of-range specs,
        or None to fall back to a full 200 OK response.
        """
        if not header:
            return None
        value = header.strip()
        if not value.lower().startswith("bytes="):
            return None
        spec = value[6:].strip()
        if not spec or "," in spec or "-" not in spec:
            return None
        start_s, end_s = spec.split("-", 1)
        start_s = start_s.strip()
        end_s = end_s.strip()
        if total_size == 0:
            return "unsatisfiable"
        try:
            if not start_s:
                if not end_s:
                    return None
                suffix = int(end_s)
                if suffix <= 0:
                    return "unsatisfiable"
                start = max(0, total_size - suffix)
                return (start, total_size - 1)
            start = int(start_s)
            if start < 0 or start >= total_size:
                return "unsatisfiable"
            end = int(end_s) if end_s else (total_size - 1)
            if end < start:
                return "unsatisfiable"
            return (start, min(end, total_size - 1))
        except ValueError:
            return None

    def send_head(self):
        self.framework_etag = None
        self._range_span = None
        path = urlsplit(self.path).path
        if "/_framework/" in path and path.endswith((".js", ".data")):
            try:
                info = os.stat(self.translate_path(path))
            except OSError:
                return super().send_head()
            self.framework_etag = f'"{info.st_mtime_ns:x}-{info.st_size:x}"'
            if self.headers.get("If-None-Match") == self.framework_etag:
                self.send_response(304)
                self.end_headers()
                return None

        range_header = self.headers.get("Range")
        if range_header:
            fs_path = self.translate_path(path)
            if os.path.isfile(fs_path):
                try:
                    f = open(fs_path, "rb")
                except OSError:
                    return super().send_head()
                try:
                    st = os.fstat(f.fileno())
                    parsed = self.parse_byte_range(range_header, st.st_size)
                    if parsed == "unsatisfiable":
                        f.close()
                        self.send_response(416)
                        self.send_header("Content-Range", f"bytes */{st.st_size}")
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return None
                    if parsed is not None:
                        start, end = parsed
                        length = end - start + 1
                        f.seek(start)
                        self._range_span = (start, length)
                        self.send_response(206)
                        self.send_header("Content-type", self.guess_type(fs_path))
                        self.send_header("Content-Range", f"bytes {start}-{end}/{st.st_size}")
                        self.send_header("Content-Length", str(length))
                        self.send_header("Last-Modified", self.date_time_string(st.st_mtime))
                        self.end_headers()
                        return f
                    f.close()
                except Exception:
                    f.close()
                    raise

        return super().send_head()

    def copyfile(self, source, outputfile):
        span = getattr(self, "_range_span", None)
        if span is None:
            return super().copyfile(source, outputfile)
        self._range_span = None
        remaining = span[1]
        while remaining > 0:
            chunk = source.read(min(65536, remaining))
            if not chunk:
                break
            outputfile.write(chunk)
            remaining -= len(chunk)

    def end_headers(self):
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("Access-Control-Expose-Headers", "Content-Range, Accept-Ranges")
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        # require-corp for production parity (Safari implements only this
        # spelling; the Web panel's iframe carries its own credentialless
        # attribute, which is what actually governs nested documents).
        # Previous rationale, kept for context:
        # credentialless rather than require-corp. Both confer the cross-origin
        # isolation SharedArrayBuffer needs, but require-corp additionally
        # demands that every embedded subresource opt in with its own
        # Cross-Origin-Resource-Policy header — which ordinary websites do not
        # send, so the editor's Web panel iframe is blocked before it loads and
        # the panel sits there empty. credentialless drops that demand and
        # sends cross-origin subrequests without credentials instead.
        # Chromium-only: Firefox confers isolation for require-corp alone, so a
        # Firefox host would have to choose between threads and the panel.
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        path = urlsplit(self.path).path
        policy = "no-store"
        if re.search(r"/_framework/[^/]+\.[a-z0-9]{10}\.wasm$", path):
            policy = "public, max-age=31536000, immutable"
        elif getattr(self, "framework_etag", None):
            # The editor patches the SDK JavaScript after it assigns the file name.
            self.send_header("ETag", self.framework_etag)
            policy = "no-cache"
        self.send_header("Cache-Control", policy)
        super().end_headers()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=".", help="directory to serve")
    parser.add_argument("--port", type=int, default=8080)
    parser.add_argument("--bind", default="127.0.0.1")
    args = parser.parse_args()

    os.chdir(args.root)
    server = WasmServer((args.bind, args.port), WasmHandler)
    print(f"serving {os.getcwd()} at http://{args.bind}:{args.port}/ (COOP/COEP on)")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
