"""Serve one published WebEditor build in a separate loopback browser origin."""

from http.server import ThreadingHTTPServer
import os
from pathlib import Path
import re
import secrets
import stat
import sys
import threading
from urllib.parse import quote

from prepare_engine_change import require

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Web"))
import serve
from stage_web_editor import kLogo, kModule, kNotices
sys.path.pop(0)


def _identity(info):
    return (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns, info.st_nlink)


def _published(receipt):
    """Pin the staged file set without copying a second WebAssembly build."""
    root = Path(receipt["webRoot"])
    require(root.is_absolute() and root.resolve(strict=True) == root and root.is_dir(),
            "Use the absolute, unlinked path of a published site.")
    files = {}

    def visit(folder):
        for path in folder.iterdir():
            info = path.lstat()
            require(not path.name.startswith(".") and not path.is_symlink(),
                    "A preview cannot contain hidden files or links.")
            if stat.S_ISDIR(info.st_mode):
                visit(path)
            else:
                require(stat.S_ISREG(info.st_mode) and info.st_nlink == 1,
                        "A preview must contain only regular, unlinked files.")
                files[quote(path.relative_to(root).as_posix())] = (path, _identity(info))

    visit(root)
    top = {"index.html", "revision.txt", kLogo, kNotices}
    if "lucia-offline.js" in files:
        top.add("lucia-offline.js")
    bundles = {name.split("/")[0] for name in files} - top
    require(top <= files.keys() and len(bundles) == 1, "Expected a staged WebEditor site.")
    bundle = bundles.pop()
    require(re.fullmatch("managed-[a-f0-9]{12}", bundle) and f"{bundle}/{kModule}" in files
            and all(name in top or name in (f"{bundle}/{kModule}", f"{bundle}/recovery.mjs") or name.startswith(f"{bundle}/_framework/")
                    for name in files), "Unexpected WebEditor assets.")
    require((root / "revision.txt").read_text().strip() == receipt["baseSha"],
            "The staged site revision changed.")
    files[""] = files["index.html"]
    return files


# Use the common managed-runtime backlog policy when the checkout has it.
# Older editor branches still need space for simultaneous worker requests.
if hasattr(serve, "WasmServer"):
    _Server = serve.WasmServer
else:
    class _Server(ThreadingHTTPServer):
        request_queue_size = max(64, ThreadingHTTPServer.request_queue_size)


class _Handler(serve.WasmHandler):
    def log_message(self, *args):
        pass  # The request path contains the preview key.

    def setup(self):
        super().setup()
        self.connection.settimeout(10)

    def send_header(self, keyword, value):
        # The development server normally advertises range headers to other origins.
        if not keyword.lower().startswith("access-control-"):
            super().send_header(keyword, value)

    def end_headers(self):
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "frame-ancestors 'none'")
        super().end_headers()

    def send_error(self, code, message=None, explain=None):
        self.path = "/"  # Never parse an untrusted request target in WasmHandler.end_headers.
        super().send_error(code)

    def list_directory(self, path):
        self.send_error(404)

    def translate_path(self, path):
        return str(self.asset)

    def send_head(self):
        url = self.path.partition("?")[0]
        if (self.headers.get_all("Host") != [self.server.host]
                or not url.startswith(self.server.prefix) or self.server.stopped):
            return self.send_error(404)
        item = self.server.assets.get(url[len(self.server.prefix):])
        if not item:
            return self.send_error(404)
        self.asset, self.identity = item
        try:
            if self.asset.resolve(strict=True) != self.asset or _identity(self.asset.lstat()) != self.identity:
                return self.send_error(404)
        except (OSError, RuntimeError):
            return self.send_error(404)
        return super().send_head()

    def copyfile(self, source, outputfile):
        # Check the actual handle too, in case the file changed during open.
        if _identity(os.fstat(source.fileno())) == self.identity and not self.server.stopped:
            super().copyfile(source, outputfile)


class WebPreview:
    candidate = None  # The original browser and the preview tab both belong to the user.

    def __init__(self, original_origin, ready):
        require(isinstance(original_origin, str)
                and re.fullmatch(r"https?://(?:127[.]0[.]0[.]1|localhost):[0-9]{1,5}", original_origin)
                and 0 < int(original_origin.rsplit(":", 1)[1]) <= 65535,
                "Use a local WebEditor origin with a port.")
        self.original_port = int(original_origin.rsplit(":", 1)[1])
        self.ready = ready
        self.server = self.preview_info = None

    def summary(self):
        return dict(active="original", target="web", original=dict(buildCommit="WebEditor", image=None),
                    preview=dict(self.preview_info) if self.preview_info else None)

    def preview(self, version):
        require(self.server is None, "Stop the current preview server before opening another.")
        receipt = self.ready()
        require(isinstance(version, str) and version and receipt["version"] == version,
                "Check the latest ready build before previewing it.")
        assets = _published(receipt)
        server = _Server(("127.0.0.1", 0), _Handler)
        try:
            require(server.server_port != self.original_port, "Preview needs a different browser origin. Try again.")
            server.host = f"127.0.0.1:{server.server_port}"
            server.prefix = "/" + secrets.token_urlsafe(32) + "/"
            server.assets = assets
            server.stopped = False
            require(self.ready() == receipt, "The build changed during preview startup.")
            self.thread = threading.Thread(target=server.serve_forever, kwargs=dict(poll_interval=.05), daemon=True)
            self.thread.start()
        except BaseException:
            server.server_close()
            raise
        self.server = server
        self.preview_info = dict(version=version, buildCommit=receipt["baseSha"], image=None,
                                 url="http://" + server.host + server.prefix)

    def switch(self, destination):
        raise ValueError("Select the browser tab you want to use.")

    def capture(self):
        raise ValueError("Browser tab capture is unavailable.")

    def discard(self):
        require(self.server is not None, "No web preview is running.")
        self.close()

    def close(self):
        if self.server is not None:
            self.server.stopped = True
            self.server.shutdown()
            self.thread.join()
            self.server.server_close()
            self.server = self.preview_info = None
