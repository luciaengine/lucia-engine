#!/usr/bin/env python3
"""Keep two trusted, staged WebEditors in one local window, each with its own storage."""

import argparse
from contextlib import ExitStack
import io
import json
import os
from pathlib import Path
import re
import secrets
import threading
from types import SimpleNamespace
from urllib.parse import urlencode
import webbrowser

from prepare_engine_change import require
from web_preview import _Handler, _Server, _identity, _published, kModule


class SessionHandler(_Handler):
    def send_header(self, keyword, value):
        if getattr(self, "embedded", False):
            if keyword == "Content-Security-Policy":
                value = "frame-ancestors " + self.server.parent_origin
            # The preview is on a different loopback site so its startup can run independently.
            # Only this document can be embedded and only by the exact parent above.
            if keyword == "Cross-Origin-Resource-Policy" and self.server.role == "preview":
                value = "cross-origin"
        super().send_header(keyword, value)

    def do_POST(self):
        # Only the local supervisor may request a verified publication. Never accept a path or a command.
        server = self.server
        if (not getattr(server, "feed", None) or server.stopped or self.path != server.feed_path
                or self.headers.get_all("Host") != [server.host]
                or self.headers.get_all("Origin") != [server.parent_origin]
                or self.headers.get("Content-Length", "0") != "0"
                or self.headers.get("Transfer-Encoding")):
            return self.send_error(404)
        key = self.headers.get("X-Lucia-Window", "")
        action = self.headers.get("X-Lucia-Action", "")
        if not re.fullmatch("[a-f0-9]{32}", key) or action not in ("check", "load", "close"):
            return self.send_error(404)
        payload = json.dumps(server.feed.request(key, action)).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def send_head(self):
        self.embedded = False
        path = self.path.partition("?")[0]
        server = self.server
        if self.headers.get_all("Host") != [server.host] or server.stopped:
            return self.send_error(404)
        if path == server.prefix:
            name, mime = None, "text/html"
        elif path in server.pages:
            name, mime = server.pages[path]
        else:
            return super().send_head()
        if name is None:
            asset, identity = server.assets[""]
            try:
                if asset.resolve(strict=True) != asset or _identity(asset.lstat()) != identity:
                    return self.send_error(404)
                with asset.open("rb") as stream:
                    if _identity(os.fstat(stream.fileno())) != identity:
                        return self.send_error(404)
                    original = stream.read()
                    if _identity(os.fstat(stream.fileno())) != identity or server.stopped:
                        return self.send_error(404)
            except (OSError, RuntimeError):
                return self.send_error(404)
            self.embedded = True
            meta = (f'<meta name="lucia-versions" data-role="{server.role}" '
                    f'content="{server.parent_origin}">')
            payload = original.replace(b"<head>", b"<head>\n" + meta.encode(), 1)
        else:
            payload = name
        self.send_response(200)
        self.send_header("Content-Type", mime + "; charset=utf-8")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        return io.BytesIO(payload)

    def copyfile(self, source, outputfile):
        if isinstance(source, io.BytesIO):
            outputfile.write(source.getvalue())
        else:
            super().copyfile(source, outputfile)


def mount(server, root, role, parent, project):
    revision = (root / "revision.txt").read_text().strip()
    require(re.fullmatch(r"[a-f0-9]{7,64}", revision), "Expected a staged WebEditor revision.")
    server.assets = _published(dict(webRoot=str(root), baseSha=revision))
    require(b"<head>" in server.assets[""][0].read_bytes(), "Missing WebEditor page header.")
    entry = next(path for name, (path, _) in server.assets.items() if name.endswith("/" + kModule))
    require("lucia-versions/1" in entry.read_text(), "Rebuild both WebEditors with live switching support.")
    server.pages = {}
    server.stopped = False
    server.role = role
    server.parent_origin = parent
    # Different ports alone can still share a browser renderer and block the original on startup.
    server.host = ("127.0.0.1:" if role == "original" else "localhost:") + str(server.server_port)
    server.prefix = "/" + secrets.token_urlsafe(32) + "/"
    url = "http://" + server.host + server.prefix + "?" + urlencode({"project": "/project/" + project}, safe="/")
    return dict(url=url, revision=revision[:9], bundle=entry.parent.name)


def start_preview(stack, site, origin, project, original):
    server = stack.enter_context(_Server(("127.0.0.1", 0), SessionHandler))
    info = mount(server, site, "preview", origin, project)
    require(original["bundle"] != info["bundle"], "These are the same WebEditor build.")
    thread = threading.Thread(target=server.serve_forever, kwargs=dict(poll_interval=.1), daemon=True)
    thread.start()

    @stack.callback
    def stop():
        server.stopped = True
        server.shutdown()
        thread.join()

    return info


class Publications:
    """Hold one immutable, separately served preview per window until that window replaces it."""

    def __init__(self, args, origin, project, original):
        import background_build as worker
        self.worker = worker
        self.args = args
        self.origin = origin
        self.project = project
        self.original = original
        self.windows = {}
        self.lock = threading.Lock()
        self.closed = False
        worker.validate(args)

    def request(self, key, action):
        try:
            if action == "check":
                result = self.worker.status(self.args)
                return dict(state=result["state"], version=result.get("version"))
            with self.lock:
                if self.closed:
                    return dict(state="closed")
                if action == "close":
                    self.windows.pop(key, ExitStack()).close()
                    return dict(state="closed")
                # Reuse the worker's request, ownership, digest and full staged-asset checks.
                receipt = self.worker.ready_version(self.args)
                with ExitStack() as pending:
                    info = start_preview(pending, Path(receipt["webRoot"]), self.origin, self.project, self.original)
                    current = self.worker.status(self.args)
                    require(current.get("version") == receipt["version"] and current["state"] == "ready",
                            "The publication changed during launch.")
                    self.windows.pop(key, ExitStack()).close()
                    self.windows[key] = pending.pop_all()
                    return dict(state="ready", version=receipt["version"], preview=info)
        except (OSError, RuntimeError, ValueError, KeyError, TypeError):
            return dict(state="unavailable")

    def close(self):
        with self.lock:
            self.closed = True
            for window in self.windows.values():
                window.close()
            self.windows.clear()


def serve(original, preview, project, port=0, launch=False, follow=None):
    require(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9 _.-]{0,95}", project), "Select a single named browser project.")
    require(original != preview, "Select a different build for the preview.")
    require((preview is None) != (follow is None), "Choose a preview site or a prepared WebEditor request.")
    with ExitStack() as stack:
        first = stack.enter_context(_Server(("127.0.0.1", port), SessionHandler))
        origin = "http://127.0.0.1:" + str(first.server_port)
        source = mount(first, original, "original", origin, project)
        base = "/" + secrets.token_urlsafe(32) + "/"
        config = dict(original=source, project=project)
        if follow:
            first.feed = Publications(follow, origin, project, source)
            first.feed_path = base + "publication"
            stack.callback(first.feed.close)
            config["follow"] = True
        else:
            config["preview"] = start_preview(stack, preview, origin, project, source)
        for name, mime in (("", "text/html"), ("web_session.mjs", "text/javascript")):
            first.pages[base + name] = (Path(__file__).with_name(name or "web_session.html").read_bytes(), mime)
        first.pages[base + "versions.json"] = (json.dumps(config).encode(), "application/json")
        try:
            print("Lucia WebEditor", origin + base, flush=True)
            print("Keep this window open while editing. Press Control+C to stop.", flush=True)
            if launch:
                webbrowser.open(origin + base)
            first.serve_forever()
        except KeyboardInterrupt:
            pass
        finally:
            first.stopped = True


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", required=True, type=Path)
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--preview", type=Path)
    target.add_argument("--intent-id", help="Follow ready versions of this prepared WebEditor request.")
    parser.add_argument("--workspace", type=Path)
    parser.add_argument("--engine", type=Path)
    parser.add_argument("--source-project", type=Path)
    parser.add_argument("--project", required=True)
    parser.add_argument("--port", type=int, default=48985)
    parser.add_argument("--open", action="store_true")
    args = parser.parse_args()
    follow = None
    if args.intent_id:
        if not all((args.workspace, args.engine, args.source_project)):
            parser.error("--intent-id requires --workspace, --engine and --source-project")
        follow = SimpleNamespace(workspace=args.workspace, engine=args.engine, project=args.source_project,
                                 intent_id=args.intent_id, target="web")
    serve(args.original.absolute(), args.preview and args.preview.absolute(), args.project, args.port, args.open, follow)
