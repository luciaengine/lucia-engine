"""Attach to one explicit macOS editor or start an isolated preview of saved work."""

import ctypes
import errno
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import socket
import stat
import subprocess
import tempfile


_METHODS = frozenset({
    "get_editor_state", "creator_session_status", "creator_list_tuning_keys",
    "creator_apply_edit_command", "creator_customize_editor", "get_camera",
    "set_play_mode", "take_screenshot", "shutdown", "preview_gameplay", "get_frame_phases",
})
_RESERVED = (9998, 9999)
# Match ProjectRevisions.cpp. The asset database contains its append-only journal.
_TREES = ("Assets", "Scripts", "Source", "Managed", "Packages", "ProjectSettings")
_FILES = ("game.config", "AssetDatabase.assetdb", ".Editor/ProjectSettings.json",
          "CMakeLists.txt", "CMakePresets.json", "packages.json")
_SKIP = {".git", ".lucia", ".autosave", ".autosaves", ".cache", "node_modules", "__pycache__"}
_clonefile = getattr(ctypes.CDLL(None, use_errno=True), "clonefile", None)


def clone_bundle(app, clone):
    """Try one local snapshot. Leave the recursive copy for unsupported filesystems."""
    if _clonefile is None:
        return False
    # Keep relative framework links and ACLs. Never link the writable destination files.
    if _clonefile(os.fsencode(app), os.fsencode(clone), 1 | 4) == 0:  # CLONE_NOFOLLOW | CLONE_ACL
        return True
    error = ctypes.get_errno()
    if error in (errno.EXDEV, errno.ENOTSUP, errno.ENOSYS, errno.EINVAL) and not os.path.lexists(clone):
        return False
    raise OSError(error, os.strerror(error), str(app))


def _copy_file(source, dest):
    # Clone data blocks on the same APFS volume without linking the writable files.
    if _clonefile is not None:
        if _clonefile(os.fsencode(source), os.fsencode(dest), 1) == 0:  # CLONE_NOFOLLOW
            return dest
        error = ctypes.get_errno()
        if error not in (errno.EXDEV, errno.ENOTSUP, errno.ENOSYS):
            raise OSError(error, os.strerror(error), str(source))
    return shutil.copy2(source, dest, follow_symlinks=False)


def _verify_bundle(app):
    result = subprocess.run(["/usr/bin/codesign", "--verify", "--strict", str(app)],
                            capture_output=True, timeout=60)
    if result.returncode:
        raise ValueError("The preview editor failed its bundle integrity check. Rebuild the editor.")


def _copy_saved(source, dest):
    def ignore(directory, names):
        skipped = []
        for name in names:
            path = Path(directory) / name
            kind = path.lstat().st_mode
            if (name.casefold() in _SKIP or name.casefold().endswith((".autosave", ".autosave.scene"))
                    or (directory == str(source / "Managed") and name.casefold() in ("bin", "obj"))):
                skipped.append(name)
            elif not (stat.S_ISDIR(kind) or stat.S_ISREG(kind)):
                raise ValueError(f"Cannot preview linked or special file: {path}")
        return skipped

    dest.mkdir()
    if (source / ".Editor").is_symlink():
        raise ValueError("Linked project settings are unsupported.")
    for name in (*_TREES, *_FILES):
        path = source / name
        if path.is_symlink():
            raise ValueError(f"Linked project input: {path}")
        if not path.exists():
            continue
        target = dest / name
        if name in _TREES and path.is_dir():
            shutil.copytree(str(path), target, symlinks=True, ignore=ignore, copy_function=_copy_file)
        elif name in _FILES and path.is_file():
            target.parent.mkdir(exist_ok=True)
            _copy_file(path, target)
        else:
            raise ValueError(f"Expected a saved project input: {path}")


def _check_copy(root, bundle=False):
    # A framework can use relative links within its copy. A project may not
    # retain any links, including ones created while the copy was in progress.
    for directory, dirs, files in os.walk(root, onerror=_raise):
        for name in dirs + files:
            path = Path(directory) / name
            if path.is_symlink() and (not bundle or not path.resolve().is_relative_to(root)):
                raise ValueError(f"Unsafe link in preview: {path}")


def _raise(error):
    raise error


def _seed_layout(home, project, layout):
    # Recreate only the dock tree. UserSettings may include provider credentials.
    original = json.loads(Path(layout).read_bytes())
    version = original.get("schemaVersion")
    working = original.get("ui.workingLayout")
    if type(version) is not int or not isinstance(working, dict) or not isinstance(working.get("layout"), dict):
        raise ValueError("Expected a saved editor working layout.")
    fields = {"layout", "packagePanels", "separateWindowPanels", "kind", "first", "second",
              "dir", "ratio", "minFirstPx", "minSecondPx", "active", "tabs"}

    def clean(item):
        if isinstance(item, dict):
            return {k: clean(v) for k, v in item.items() if k in fields}
        if isinstance(item, list):
            return [clean(v) for v in item]
        if isinstance(item, str) and ("/" in item or "@" in item or "\\" in item):
            raise ValueError("Expected panel IDs in the working layout.")
        return item

    key = hashlib.sha1(str(project).encode()).hexdigest()[:16]
    target = home / "Library/Application Support/GameEngine/Editor/Projects" / key / "UserSettings.json"
    target.parent.mkdir(parents=True)
    target.write_text(json.dumps({"schemaVersion": version, "ui.workingLayout": clean(working)},
                                 allow_nan=False), encoding="utf-8")


def _pid_identity(pid, exe, project):
    result = subprocess.run(
        ["/bin/ps", "-ww", "-p", str(pid), "-o", "uid=", "-o", "lstart=", "-o", "command="],
        capture_output=True, text=True, timeout=10, env={**os.environ, "LC_ALL": "C"})
    fields = result.stdout.strip().split(None, 6)
    if result.returncode or len(fields) != 7 or fields[0] != str(os.getuid()):
        raise RuntimeError("Cannot verify the editor process and its owner.")
    command = fields[-1]
    binary = command.partition("/Contents/MacOS/Editor ")[0] + "/Contents/MacOS/Editor"
    roots = re.findall(r"(?:^| )--project(?:=| )(.+?)(?= --|$)", command)
    if (not command.startswith(binary + " ") or Path(binary).resolve() != exe or
            len(roots) != 1 or not Path(roots[0]).is_absolute() or Path(roots[0]).resolve() != project):
        raise RuntimeError("The process does not match the requested editor and project.")
    return tuple(fields[1:6])


def _listener(pid, port):
    result = subprocess.run(
        ["/usr/sbin/lsof", "-nP", "-a", "-p", str(pid), f"-iTCP:{port}", "-sTCP:LISTEN", "-Fpn"],
        capture_output=True, text=True, timeout=15)
    records = result.stdout.splitlines()
    if result.returncode == 1 and not records and not result.stderr.strip():
        raise ConnectionRefusedError("Editor is not listening yet.")
    if (result.returncode or [r for r in records if r.startswith("p")] != [f"p{pid}"] or
            [r for r in records if r.startswith("n")] != [f"n127.0.0.1:{port}"]):
        raise RuntimeError("Expected one loopback listener owned by the requested editor.")


class EditorProcess:
    def __init__(self, app: Path, project: Path, pid: int, port: int):
        if type(pid) is not int or pid <= 1 or type(port) is not int or not 1 <= port <= 65535 or port in _RESERVED:
            raise ValueError("Use an explicit editor PID and a non-reserved TCP port.")
        self.app = app.resolve(strict=True)
        self.project = project.resolve(strict=True)
        self.exe = self.app / "Contents/MacOS/Editor"
        if not self.exe.is_file() or self.exe.resolve() != self.exe or not self.project.is_dir():
            raise ValueError("Expected an editor application and project directory.")
        self.pid = pid
        self.port = port
        self._start = _pid_identity(pid, self.exe, self.project)
        self._child = None
        self.root = None
        self.log = None

    @classmethod
    def launch(cls, app: Path, project: Path, scene: str, root: Path, layout=None):
        app = app.resolve(strict=True)
        project = project.resolve(strict=True)
        root = root.resolve()
        if root.is_relative_to(project) or root.is_relative_to(app):
            raise ValueError("Keep the preview workspace outside the game and editor.")
        relative = Path(scene)
        if relative.is_absolute() or ".." in relative.parts or relative.parts[:1] != ("Assets",) or relative.suffix != ".scene":
            raise ValueError("Use a saved .scene path relative to the project, under Assets.")
        root.mkdir(parents=True, exist_ok=True)
        folder = Path(tempfile.mkdtemp(prefix="preview-", dir=root))
        child = None
        try:
            copy = folder / "Project"
            _copy_saved(project, copy)
            _check_copy(copy)
            if not (copy / relative).is_file():
                raise ValueError("The requested scene is missing from the saved project.")
            clone = folder / "Editor.app"
            if not clone_bundle(app, clone):
                subprocess.run(["/bin/cp", "-cR", str(app), str(clone)], check=True)
            _check_copy(clone, bundle=True)
            exe = clone / "Contents/MacOS/Editor"
            if exe.resolve() != exe or not exe.is_file():
                raise ValueError("Missing or linked preview executable.")
            _verify_bundle(clone)
            home = folder / "Home"
            temp = folder / "Temp"
            home.mkdir()
            temp.mkdir()
            _seed_layout(home, copy, layout or Path(__file__).with_name("preview_layout.json"))
            with socket.socket() as reservation:
                reservation.bind(("127.0.0.1", 0))
                port = reservation.getsockname()[1]
                if port in _RESERVED:
                    raise RuntimeError("Reserved debug port.")
            env = {k: v for k, v in os.environ.items() if not k.startswith(("GE_", "LUCIA_"))}
            if "DOTNET_ROOT" not in env and (Path.home() / ".dotnet").is_dir():
                env["DOTNET_ROOT"] = str(Path.home() / ".dotnet")
            env.update(HOME=str(home), CFFIXED_USER_HOME=str(home), DOTNET_CLI_HOME=str(home),
                       TMPDIR=str(temp), GE_AUDIO_OUTPUT="silent", GE_FORCE_HDR_OUTPUT="Off", GE_EDITOR_DEBUG_PORT=str(port),
                       GE_EDITOR_PREVIEW_RECEIVER="1", GE_EDITOR_ASSETS_ROOT=str(home / "EditorAssets"))
            log = folder / "editor.log"
            with log.open("xb") as stream:
                child = subprocess.Popen(
                    [str(exe), "--start-unfocused", "--refuse-pointer-lock", "--debug-port", str(port),
                     "--project", str(copy), "--scene", str(relative)],
                    cwd=folder, env=env, stdin=subprocess.DEVNULL, stdout=stream, stderr=subprocess.STDOUT)
            preview = cls(clone, copy, child.pid, port)
            preview._child = child
            preview.root = folder
            preview.log = log
            return preview
        except BaseException:
            if child is not None:
                _stop(child)
            shutil.rmtree(folder)
            raise

    def exited(self):
        return self.root is not None and (self._child is None or self._child.poll() is not None)

    def rpc(self, method, **params):
        if method not in _METHODS or "activateGameView" in params:
            raise ValueError("Unsupported preview operation.")
        if method == "preview_gameplay" and params.get("action") != "capture" and self._child is None:
            raise ValueError("The original editor can only supply gameplay.")
        if method == "shutdown" and self._child is None:
            raise ValueError("Only a preview launched here may shut down.")
        if method == "take_screenshot" and params not in (
                {"target": "window"}, {"target": "game"}, {"target": "panel", "panelId": "GameView"}):
            raise ValueError("Capture the Game View or editor window only.")
        if self.exited():
            raise RuntimeError("The preview editor exited.")
        if self.port in _RESERVED or _pid_identity(self.pid, self.exe, self.project) != self._start:
            raise RuntimeError("The editor identity changed.")
        _listener(self.pid, self.port)
        request = json.dumps({"method": method, "params": params, "id": "1"}, allow_nan=False)
        with socket.create_connection(("127.0.0.1", self.port), timeout=55) as sock:
            sock.sendall((request + "\n").encode())
            with sock.makefile("rb") as stream:
                line = stream.readline(16 * 1024 * 1024)
        if not line.endswith(b"\n"):
            raise RuntimeError("Incomplete editor reply.")
        reply = json.loads(line)
        if not isinstance(reply, dict) or "error" in reply or reply.get("ok") is False or str(reply.get("id")) != "1":
            raise RuntimeError(f"Editor refused {method}: {str(reply)[:500]}")
        return reply.get("result", reply)

    def close(self):
        child = self._child
        if child is None:
            return
        if child.poll() is None:
            try:
                self.rpc("shutdown")
                child.wait(timeout=12)
            except (OSError, ValueError, RuntimeError, subprocess.SubprocessError):
                _stop(child)
        self._child = None
        shutil.rmtree(self.root)


def _stop(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=12)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait(timeout=12)
