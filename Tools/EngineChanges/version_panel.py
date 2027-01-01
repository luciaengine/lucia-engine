#!/usr/bin/env python3
"""Share reversible native editor previews with a local browser or Lucia Web panel."""

import argparse
import http.server
import json
import re
import secrets
import subprocess
import sys
import threading
from pathlib import Path

import background_build as worker
from build_frames import BuildFrames
from editor_process import EditorProcess
from live_preview import LivePreview
from prepare_engine_change import request_folder, require, unique_object


ACTIONS = ("watch", "stop", "preview", "return", "resume", "capture", "discard")
ASSETS = {"/": ("versions.html", "text/html"), "/versions.css": ("versions.css", "text/css"),
          "/versions.mjs": ("versions.mjs", "text/javascript")}


class Panel:
    """Serialize commands across tabs. Frame sampling is independent of the command queue."""

    def __init__(self, request, live, read_build, control):
        self.request = request
        self.live = live
        self.read_build = read_build
        self.control = control
        self.lock = threading.Lock()
        self.thread = None
        self.generation = 0
        self.images = 0
        self.busy = self.error = None
        self.recovery_failed = False
        self.snapshot = self.live.summary()
        self.frames = None if self.snapshot.get("target") == "web" else BuildFrames(live.original.editor, read_build)

    def build(self):
        try:
            build = self.read_build()
            return {k: build.get(k) for k in ("state", "running", "watch", "version", "progress", "error",
                                              "buildId", "buildSeconds", "buildKind")}
        except (OSError, ValueError, RuntimeError, KeyError) as error:
            return dict(state="failed", version=None, running=False, error=str(error))

    def submit(self, body):
        require(isinstance(body, dict), "Expected an action.")
        action = body.get("action")
        status = action == "status"
        if status:
            require(set(body) <= {"action", "images"}, "Unexpected status fields.")
        else:
            require(action in ACTIONS and set(body) == {"action", "generation", "version"}
                    and type(body["generation"]) is int, "Unknown command or invalid fields.")
            if self.snapshot.get("target") == "web":
                require(action not in ("capture", "return", "resume"), "Switch WebEditor tabs in the browser.")
        build = self.build()
        build_id = build.pop("buildId", None)
        with self.lock:
            if self.frames and status:
                self.frames.observe(build, build_id, not self.busy and self.snapshot["active"] == "original")
            if not status:
                if self.busy or self.generation != body["generation"]:
                    raise RuntimeError("The session changed. Check its current state.")
                if action == "preview" and (build["state"] != "ready" or body["version"] != build["version"]):
                    raise RuntimeError("Check the latest ready build before switching.")
                self.busy = action
                self.error = None
                self.generation += 1
                self.thread = threading.Thread(target=self.execute, args=(action, body["version"]))
                self.thread.start()
            result = dict(self.snapshot, generation=self.generation, images=self.images, request=self.request,
                          busy=self.busy, error=self.error, build=build)
            if not status or body.get("images") == self.images:
                for side in ("original", "preview"):
                    if result[side]:
                        result[side] = {k: v for k, v in result[side].items() if k != "image"}
            return result

    def execute(self, action, version):
        error = None
        try:
            if action in ("watch", "stop"):
                self.control(action)
            elif action == "preview":
                self.live.preview(version)
            elif action in ("return", "resume"):
                self.live.switch("original" if action == "return" else "preview")
                error = self.live.warning
            elif action == "capture":
                self.live.capture()
            elif action == "discard":
                self.live.discard()
            elif action == "recover" and self.live.recover():
                error = "Preview closed. The original session is available."
        except Exception as problem:
            error = str(problem) or "The operation failed."
        with self.lock:
            self.snapshot = self.live.summary()
            self.recovery_failed = action == "recover" and self.live.candidate is not None
            if action in ("preview", "capture", "discard", "recover"):
                self.images += 1
            self.error = error
            self.generation += 1
            self.busy = None

    def check_child(self):
        with self.lock:
            if not self.busy and not self.recovery_failed and self.live.candidate and self.live.candidate.editor.exited():
                self.busy = "recover"
                self.thread = threading.Thread(target=self.execute, args=("recover", None))
                self.thread.start()

    def close(self):
        if self.thread:
            self.thread.join()
        self.live.close()


class LocalServer(http.server.ThreadingHTTPServer):
    daemon_threads = False

    def service_actions(self):
        self.panel.check_child()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass  # Never persist session keys, URLs or project information.

    def setup(self):
        super().setup()
        self.connection.settimeout(4)

    def send(self, code, payload, mime="application/json"):
        if isinstance(payload, dict):
            payload = json.dumps(payload, allow_nan=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(payload)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("Content-Security-Policy", "frame-ancestors " + self.server.parent)
        self.end_headers()
        self.wfile.write(payload)

    def allowed(self):
        return self.headers.get_all("Host") == [self.server.host]

    def do_GET(self):
        if not self.allowed() or self.path not in ASSETS:
            return self.send(404, {"error": "Unknown resource."})
        name, mime = ASSETS[self.path]
        self.send(200, Path(__file__).with_name(name).read_bytes(), mime)

    def do_POST(self):
        if (self.path != "/session" or not self.allowed()
                or self.headers.get_all("Origin") != ["http://" + self.server.host]
                or self.headers.get_content_type() != "application/json"
                or not secrets.compare_digest(self.headers.get("Authorization", "").encode(),
                                              ("Bearer " + self.server.token).encode())):
            return self.send(403, {"error": "Check the session key and origin."})
        try:
            count = int(self.headers.get("Content-Length", "0"))
            require(0 < count <= 2048 and not self.headers.get("Transfer-Encoding"), "Invalid body size.")
            body = json.loads(self.rfile.read(count), object_pairs_hook=unique_object)
            result = self.server.panel.submit(body)
        except (ValueError, RecursionError):
            return self.send(400, {"error": "Invalid panel request."})
        except RuntimeError as error:
            return self.send(409, {"error": str(error)})
        self.send(200, result)


def serve(panel, parent=None):
    if parent:
        require(re.fullmatch(r"https?://(?:127[.]0[.]0[.]1|localhost):[0-9]{1,5}", parent)
                and 0 < int(parent.rsplit(":", 1)[1]) <= 65535, "Use a local WebEditor origin with a port.")
    server = LocalServer(("127.0.0.1", 0), Handler)
    server.host = "127.0.0.1:" + str(server.server_port)
    server.panel = panel
    server.token = secrets.token_urlsafe(32)
    server.parent = parent or "'none'"
    return server


def control(args, action):
    command = ["start", "--watch", "--jobs", str(args.jobs)] if action == "watch" else ["stop"]
    result = subprocess.run([sys.executable, "-B", worker.__file__, *command, "--engine", str(args.engine),
                             "--project", str(args.project), "--intent-id", args.intent_id,
                             "--workspace", str(args.workspace), "--target", args.target], capture_output=True, text=True)
    if result.returncode:
        raise ValueError(json.loads(result.stderr)["error"])


def connect(args):
    request = worker.validate(args)
    if args.target == "web":
        from web_preview import WebPreview
        live = WebPreview(args.web_origin, lambda: worker.ready_version(args))
        return Panel(request["summary"], live, lambda: worker.status(args), lambda action: control(args, action))
    require(not args.app.resolve().is_relative_to(Path(request["checkout"])),
            "Run the original from an isolated editor copy outside the build checkout.")
    original = EditorProcess(args.app, args.project, args.pid, args.port)

    def launch(receipt, scene):
        return EditorProcess.launch(Path(receipt["editorApp"]), original.project, scene,
                                    request_folder(args) / "previews", layout=args.layout)

    live = LivePreview(original, lambda: worker.ready_version(args), launch)
    return Panel(request["summary"], live, lambda: worker.status(args), lambda action: control(args, action))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--intent-id", required=True)
    parser.add_argument("--target", choices=["native", "web"], default="native")
    parser.add_argument("--app", type=Path, help="An already running isolated Editor.app.")
    parser.add_argument("--pid", type=int)
    parser.add_argument("--port", type=int, help="Debug port owned by that editor.")
    parser.add_argument("--layout", type=Path, help="Trusted working layout with Game View visible.")
    parser.add_argument("--web-origin", help="Optional trusted local WebEditor origin allowed to embed the panel.")
    parser.add_argument("--jobs", type=int, choices=[1, 2], default=2)
    args = parser.parse_args()
    if args.target == "native" and not (args.app and args.pid and args.port):
        parser.error("Provide --app, --pid and --port for the original editor in Play.")
    if args.target == "web" and not args.web_origin:
        parser.error("Provide --web-origin with the original local WebEditor origin.")
    panel = connect(args)
    with serve(panel, args.web_origin) as server:
        print("Open http://" + server.host + "/ and enter the following temporary key.", flush=True)
        print(server.token, flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            panel.close()


if __name__ == "__main__":
    main()
