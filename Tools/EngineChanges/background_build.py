#!/usr/bin/env python3
"""Build a prepared Lucia Editor worktree without replacing the open editor."""

import argparse
import hashlib
import json
import os
import platform
import re
import select
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import uuid
from pathlib import Path

from editor_process import clone_bundle
from prepare_engine_change import expected_request, git, repository, request_folder, require, unique_object, verify_checkout

PRESET = "macos-arm64-ninja"
BUNDLE = "bin/DebugFast/Apps/Editor/Editor.app"
EXECUTABLE = "Contents/MacOS/Editor"
ERRORS = (OSError, ValueError, RuntimeError)


def local(path):
    require(path.resolve() == path, f"Unexpected link at {path}")
    return path


def save(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as file:
        file.write(json.dumps(data).encode())
    os.replace(file.name, path)


def load(path):
    data = json.loads(local(path).read_bytes(), object_pairs_hook=unique_object)
    require(isinstance(data, dict), f"Invalid record at {path}")
    return data


def locked(file, *, reader=False):
    import fcntl
    try:
        mode = fcntl.LOCK_SH if reader else fcntl.LOCK_EX
        fcntl.flock(file, mode | fcntl.LOCK_NB)
        return False
    except BlockingIOError:
        return True


def file_hash(path):
    digest = hashlib.sha256()
    with path.open("rb") as file:
        for chunk in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def source_digest(request, entries=None):
    # The verified base accounts for clean files. Include staged and untracked edits.
    root = Path(request["checkout"])
    changes = git(root, "status", "--porcelain", "--no-renames", "-zuall", "--", ".", ":(exclude)build")
    digest = hashlib.sha256(request["baseSha"].encode())
    for item in sorted(changes.split("\0")[:-1]):
        name = item[3:]
        path = root / name
        digest.update(name.encode() + b"\0")
        mode, content = None, None
        if path.is_symlink():
            content = os.readlink(path)
            digest.update(b"L" + content.encode())
        elif path.exists():
            require(path.is_file(), f"Unsupported source entry {name}")
            mode, content = path.stat().st_mode, file_hash(path)
            digest.update(f"{mode}:{content}".encode())
        if entries is not None:
            entries[name] = (item[:2], mode, content)
        digest.update(b"\0")
    return digest.hexdigest()


def tail(log, lines=100):
    if not local(log).exists():
        return ""
    with log.open("rb") as file:
        file.seek(max(0, log.stat().st_size - 65536))
        return "\n".join(file.read().decode(errors="replace").splitlines()[-lines:])


def validate(args):
    request = expected_request(args)
    verify_checkout(request)
    if getattr(args, "target", "native") == "web":
        import web_build
        web_build.build_directory(Path(request["checkout"]))
    else:
        local(Path(request["checkout"]) / "build" / PRESET / BUNDLE / EXECUTABLE)
    return request


def status(args, *, refresh=False):
    """Read the most recent worker report. Refresh sources before using a one-shot result."""
    folder = local(request_folder(args))
    log = folder / "build.log"
    path = folder / "build.json"
    result = load(path) if path.exists() else dict(state="idle", version=None, editorApp=None)
    running = False
    lock = local(folder / "build.lock")
    if lock.exists():
        with lock.open("rb") as file:
            running = locked(file, reader=True)
    target = getattr(args, "target", "native")
    if result.get("target", "native") != target:
        return dict(state="busy" if running else "idle", running=running, target=target, version=None,
                    error="Another target is building in this checkout." if running else None)
    require(isinstance(result.get("state"), str), "Missing build state.")
    result.update(running=running, progress=None, log=str(log))
    stop = folder / "stop.json"
    if running and stop.exists() and load(stop).get("runId") == result.get("runId"):
        result.update(state="stopping", version=None, editorApp=None)
    if not running and result["state"] in ("starting", "configuring", "building", "packaging", "stopping"):
        result.update(state="failed", error="Worker exited before completing.")
    if result["state"] == "building" and result.get("buildKind") != "ui":
        progress = re.findall(r"\[(\d+)/(\d+)\]", tail(log).rsplit("== building ==", 1)[-1])
        if progress:
            done, total = progress[-1]
            result["progress"] = dict(done=int(done), total=int(total))
    if refresh and result["state"] == "ready":
        try:
            request = validate(args)
            require(source_digest(request) == result.get("sourceDigest"), "Sources changed since this build.")
        except ERRORS as error:
            result.update(state="stale", error=str(error), editorApp=None, version=None)
    return result


def ready_version(args):
    result = status(args)
    receipt = verify_published(args, result)
    require(status(args).get("version") == receipt["version"], "A new build started.")
    return receipt


def verify_published(args, result, *, entries=None):
    version = result.get("version")
    require(result["state"] == "ready" and isinstance(version, str) and re.fullmatch("[0-9a-f]{32}", version),
            result.get("error") or "No current build is ready.")
    request = validate(args)
    if result.get("target") == "web":
        import web_build
        receipt = web_build.verify(request, version, source_digest(request))
        require(all(result.get(k) == v for k, v in receipt.items()), "The web build changed.")
        return receipt
    folder = request_folder(args) / "versions" / version
    app = folder / "Editor.app"
    binary = local(app / EXECUTABLE)
    receipt = load(folder / "version.json")
    require(binary.is_file() and os.access(binary, os.X_OK)
            and receipt == dict(request, version=version, editorApp=str(app),
                                editorSha256=file_hash(binary), sourceDigest=source_digest(request, entries))
            and all(result.get(key) == value for key, value in receipt.items()),
            "Sources, version receipt or editor executable changed.")
    return receipt


class Stopped(Exception):
    pass


class Stale(Exception):
    pass


class SourceSignal:
    """Keep the editor idle between edits. Reconcile periodically if an event is lost."""

    def __init__(self, root, enabled):
        self.child = None
        self.root = root
        self.node = shutil.which("node") if enabled else None

    def __enter__(self):
        if self.node:
            try:
                self.child = subprocess.Popen(
                    [self.node, str(Path(__file__).with_name("watch_sources.mjs")), str(self.root)],
                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
                self.read(3)  # Subscribe before the first source digest.
            except OSError:
                self.close()
        return self

    def read(self, timeout):
        if self.child and select.select([self.child.stdout], [], [], timeout)[0]:
            if os.read(self.child.stdout.fileno(), 65536):
                return True
            self.close()
        return False

    def wait(self, check_stop, settling):
        deadline = time.monotonic() + (0.25 if settling else 20)
        while self.child and time.monotonic() < deadline:
            check_stop()
            if self.read(0.25):
                return
        if not self.child:
            time.sleep(.8)

    def close(self):
        if self.child:
            self.child.stdin.close()
            try:
                self.child.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.child.terminate()
                self.child.wait()
            self.child.stdout.close()
            self.child = None

    def __exit__(self, *_):
        self.close()


class Worker:
    def __init__(self, args):
        self.args = args
        self.request = validate(args)
        self.root = Path(self.request["checkout"])
        self.folder = self.root.parent
        self.log = local(self.folder / "build.log")
        self.run_id = uuid.uuid4().hex
        self.low_priority = True
        self.build_id = self.build_start = None
        self.build_kind = args.target

    def record(self, state, **changes):
        result = dict(self.request, state=state, target=self.args.target, watch=self.args.watch, pid=os.getpid(), runId=self.run_id,
                      lowPriority=self.low_priority, jobs=self.args.jobs,
                      log=str(self.log), progress=None, error=None, version=None, editorApp=None, sourceDigest=None)
        # A rejected UI repack and its native fallback share one measurement window.
        if state == "building" and self.build_id is None:
            self.build_id, self.build_start = uuid.uuid4().hex, time.monotonic()
        if self.build_id and state in ("building", "packaging", "ready"):
            result["buildKind"] = self.build_kind
            result["buildId"] = self.build_id
            if state == "ready":
                result["buildSeconds"] = round(time.monotonic() - self.build_start, 3)
        result.update(changes)
        save(self.folder / "build.json", result)
        return result

    def check_stop(self):
        stop = self.folder / "stop.json"
        if stop.exists() and load(stop).get("runId") == self.run_id:
            raise Stopped

    def run(self, state, command):
        self.check_stop()
        env = dict(os.environ, CMAKE_BUILD_PARALLEL_LEVEL=str(self.args.jobs),
                   VCPKG_MAX_CONCURRENCY=str(self.args.jobs), NINJA_STATUS="[%f/%t] ")
        with local(self.log).open("ab", buffering=0) as log:
            log.write(f"\n== {state} ==\n".encode())
            self.record(state)
            child = subprocess.Popen(command, cwd=self.root, stdout=log, stderr=subprocess.STDOUT,
                                     env=env, start_new_session=True, pass_fds=(self.lock.fileno(),))
            try:
                while child.poll() is None:
                    self.check_stop()
                    time.sleep(0.2)
            finally:
                if child.returncode is None:
                    os.killpg(child.pid, signal.SIGTERM)
                    try:
                        child.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        os.killpg(child.pid, signal.SIGKILL)
                        child.wait()
            if child.returncode:
                raise subprocess.CalledProcessError(child.returncode, command)

    def check_source(self, digest):
        self.check_stop()
        require(validate(self.args) == self.request, "Accepted request changed.")
        if source_digest(self.request) != digest:
            raise Stale

    def build(self, digest, entries, previous):
        self.build_id = self.build_start = None
        self.build_kind = self.args.target
        if self.args.target == "web":
            import web_build
            web_build.build(self, digest)
            return
        output = self.root / "build" / PRESET
        cache = local(output / "CMakeCache.txt")
        if cache.exists():
            settings = cache.read_text().splitlines()
            require(f"CMAKE_HOME_DIRECTORY:INTERNAL={self.root}" in settings
                    and "CMAKE_BUILD_TYPE:STRING=DebugFast" in settings
                    and "CMAKE_GENERATOR:INTERNAL=Ninja" in settings,
                    "Use a private macos-arm64-ninja DebugFast cache for this checkout.")
        if not cache.exists() or not local(output / "build.ninja").exists():
            configure = ["cmake", "--preset", PRESET, "-B", str(output)]
            primary = repository(Path(self.request["engine"])).parent
            vcpkg = primary / "dependencies/vcpkg"
            if not (vcpkg / "scripts/buildsystems/vcpkg.cmake").is_file() and os.environ.get("VCPKG_ROOT"):
                vcpkg = Path(os.environ["VCPKG_ROOT"]).resolve()
            toolchain = vcpkg / "scripts/buildsystems/vcpkg.cmake"
            if toolchain.is_file():
                configure.append(f"-DCMAKE_TOOLCHAIN_FILE={toolchain}")
            self.run("configuring", configure)
            self.check_source(digest)
        elif previous:
            from ui_build import replacements
            prior, old_entries = previous
            try:
                edits = replacements(self.root, old_entries, entries)
                if edits:
                    self.build_kind = "ui"
                    self.record("building")
                    app = local(Path(prior["editorApp"]))
                    require(load(app.parent / "version.json") == prior, "Prior editor receipt changed.")
                    return self.publish(digest, app, edits, prior["editorSha256"])
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
                self.check_source(digest)
                with self.log.open("ab") as log:
                    log.write(f"UI repack unavailable. Building normally. {error}\n".encode())
                self.build_kind = "native"
        self.run("building", ["cmake", "--build", str(output), "--target", "Editor", "-j", str(self.args.jobs)])
        self.check_source(digest)
        bundle = output / BUNDLE
        require(local(bundle / EXECUTABLE).is_file(), "Build did not produce an editor.")
        return self.publish(digest, bundle)

    def publish(self, digest, bundle, edits=None, previous_hash=None):
        versions = local(self.folder / "versions")
        versions.mkdir(exist_ok=True)
        version = uuid.uuid4().hex
        with tempfile.TemporaryDirectory(dir=self.folder) as temp:
            clone = Path(temp) / "Editor.app"
            self.check_stop()
            self.record("packaging")
            if not clone_bundle(bundle, clone):
                self.run("packaging", ["/bin/cp", "-cR", str(bundle), str(clone)])
            self.check_stop()
            binary = local(clone / EXECUTABLE)
            require(binary.is_file() and os.access(binary, os.X_OK), "Missing packaged editor executable.")
            if edits:
                from ui_build import repack
                require(file_hash(binary) == previous_hash, "Prior editor executable changed.")
                repack(self, clone, edits)
            receipt = dict(self.request, version=version, editorApp=str(versions / version / "Editor.app"),
                           sourceDigest=digest, editorSha256=file_hash(binary))
            save(Path(temp) / "version.json", receipt)
            self.check_source(digest)
            self.check_stop()
            Path(temp).rename(versions / version)
        self.record("ready", **receipt)
        return receipt

    def work(self):
        try:
            os.nice(10)
        except PermissionError:
            self.low_priority = False
            self.args.jobs = 1
        with local(self.folder / "build.lock").open("a+b") as self.lock:
            require(not locked(self.lock), "A build worker is already running for this checkout.")
            previous = self.folder / "build.json"
            prior = load(previous) if self.args.watch and previous.exists() else {}
            print(json.dumps(dict(self.record("starting"), running=True)), flush=True)
            with SourceSignal(self.root, self.args.watch) as signal_source:
                reuse = None
                entries = {}
                if prior.get("target") == self.args.target and prior.get("state") == "ready":
                    try:
                        reuse = verify_published(self.args, prior, entries=entries)
                    except ERRORS:
                        pass  # Changed or missing builds are replaced by a fresh version.
                if reuse:
                    self.record("ready", **reuse)
                else:
                    save(self.log, {"preset": "wasm-release" if self.args.target == "web" else PRESET,
                                    "jobs": self.args.jobs})
                self.watch(signal_source, reuse, entries)

    def watch(self, signal_source, reuse, entries):
        last = reuse["sourceDigest"] if reuse else None
        previous = (reuse, entries) if reuse and self.args.target == "native" else None
        pending = None
        try:
            while True:
                self.check_stop()
                entries = {}
                digest = source_digest(self.request, entries)
                if last is not None and digest != last and digest != pending:
                    pending = digest
                    self.record("stale", error="Waiting for edits to settle.")
                elif digest != last or pending:
                    require(validate(self.args) == self.request, "Accepted request changed.")
                    last, pending = digest, None
                    try:
                        receipt = self.build(digest, entries, previous)
                        if receipt:
                            previous = receipt, entries
                    except Stale:
                        last = None
                        self.record("stale", error="Sources changed during the build.")
                    except subprocess.CalledProcessError as error:
                        self.record("failed", error=str(error))
                if not self.args.watch:
                    return
                signal_source.wait(self.check_stop, pending is not None or last is None)
                self.check_stop()
                require(expected_request(self.args) == self.request
                        and load(self.folder / "request.json") == self.request, "Accepted request changed.")
        except Stopped:
            path = self.folder / "build.json"
            report = load(path)
            if report["state"] == "ready":
                save(path, dict(report, watch=False))
            else:
                self.record("stopped")
        except ERRORS as error:
            self.record("failed", error=str(error))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["start", "status", "stop", "log"])
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--intent-id", required=True)
    parser.add_argument("--target", choices=["native", "web"], default="native")
    parser.add_argument("--jobs", type=int, choices=[1, 2], default=2)
    parser.add_argument("--watch", action="store_true")
    parser.add_argument("--lines", type=int, default=30)
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    try:
        require(platform.system() == "Darwin" and platform.machine() == "arm64", "Apple Silicon required.")
        if args.command == "start":
            if args.worker:
                Worker(args).work()
                return 0
            process = subprocess.Popen([sys.executable, "-B", str(Path(__file__).resolve()), *sys.argv[1:], "--worker"],
                                       start_new_session=True, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                       stderr=subprocess.DEVNULL)
            line = process.stdout.readline()
            require(line, "Worker failed to start.")
            result = json.loads(line)
            require(not result.get("error"), result.get("error"))
        else:
            result = status(args, refresh=args.command == "status")
            require(args.command == "status" or "log" in result, "Select the target that owns this build.")
            if args.command == "log":
                require(1 <= args.lines <= 500, "Request 1 to 500 log lines.")
                result["tail"] = tail(Path(result["log"]), args.lines)
            if args.command == "stop" and result["running"] and result.get("runId"):
                save(request_folder(args) / "stop.json", dict(runId=result["runId"]))
                result.update(state="stopping")
        print(json.dumps(result))
        return 0
    except ERRORS as error:
        print(json.dumps({"error": str(error)}), file=sys.stdout if args.worker else sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
