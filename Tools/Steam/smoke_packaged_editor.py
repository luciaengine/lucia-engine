"""Open, save, export and run a game from an isolated desktop depot copy."""

import argparse
import json
import os
import plistlib
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time

STARTUP_SCENE = "Scenes/Main.scene"
NATIVE_TICK = "First GameSystemRunner tick completed (mode=NativeAOT)"


def smoke_environment(root):
    # Keep compiler and graphics driver discovery. An inherited generator can override
    # the editor's Windows default and ignore the requested Release configuration.
    env = {key: value for key, value in os.environ.items()
           if not key.upper().startswith(("CMAKE_", "VCPKG_")) and key.upper() != "GE_LOGFILE"}
    env.update(HOME=str(root), CFFIXED_USER_HOME=str(root), APPDATA=str(root / "Roaming"),
               LOCALAPPDATA=str(root / "Local"), DOTNET_CLI_HOME=str(root), GE_LOG_FILE_LEVEL="info",
               MSBUILDDISABLENODEREUSE="1", DOTNET_CLI_USE_MSBUILD_SERVER="0")
    return env


def player_logs(root):
    # Only search the temporary user profile. The game chooses its own log folder and PID.
    for profile in (root / "Roaming", root / "Local", root / "Library"):
        yield from profile.rglob("game-*.log")


def print_diagnostics(root):
    for path in (root / "editor.log", *player_logs(root)):
        if not path.is_file():
            continue
        try:
            with path.open("rb") as stream:
                stream.seek(max(0, path.stat().st_size - 16384))
                print(f"--- {path.name} ---", stream.read().decode("utf-8", errors="replace"),
                      sep="\n", file=sys.stderr)
        except OSError as error:
            print(f"Could not read {path.name}: {error}", file=sys.stderr)


def request(port, pid, method, **params):
    with socket.create_connection(("127.0.0.1", port), timeout=30) as connection:
        stream = connection.makefile("rb")

        def call(name, arguments):
            message = {"id": name, "method": name, "params": arguments}
            connection.sendall((json.dumps(message) + "\n").encode())
            line = stream.readline()
            if not line:
                raise ConnectionError("Editor closed the debug connection")
            reply = json.loads(line)
            if not reply["ok"]:
                raise RuntimeError(reply)
            return reply["result"]

        state = call("get_editor_state", {})
        if state["pid"] != pid:
            raise RuntimeError("The debug port belongs to another editor")
        return state if method == "get_editor_state" else call(method, params)


def export(port, process, platform, project):
    def send(method, **params):
        if process.poll() is not None:
            raise RuntimeError(f"Editor exited early with {process.returncode}")
        return request(port, process.pid, method, **params)

    deadline = time.monotonic() + 300
    while time.monotonic() < deadline:
        try:
            state = send("get_editor_state")
            if state.get("sceneLoadError"):
                raise RuntimeError(state["sceneLoadError"])
            if Path(state["scenePath"]).resolve() == project / "Assets" / STARTUP_SCENE:
                break
        except (ConnectionError, socket.timeout):
            pass
        time.sleep(1)
    else:
        raise TimeoutError("Blank template scene did not open")

    send("save_scene")
    print(f"Saved {STARTUP_SCENE}. Requesting {platform} Release export.", flush=True)
    send("click_element", elementId="TopToolbarBuild")
    deadline = time.monotonic() + 120
    while True:
        time.sleep(1)
        try:
            generation = send("trigger_build", platformName=platform)["generation"]
            break
        except RuntimeError as error:
            if time.monotonic() >= deadline or not any(
                word in str(error).lower() for word in ("scan", "buildpanel not found")
            ):
                raise

    deadline = time.monotonic() + 1200
    while time.monotonic() < deadline:
        status = send("get_build_status")
        if status["generation"] != generation:
            raise RuntimeError("A different export replaced the test build")
        if not status["running"]:
            if not status["succeeded"]:
                raise RuntimeError(status)
            output = Path(status["outputDirectory"]).resolve()
            if project not in output.parents:
                raise RuntimeError(f"Unexpected export location {output}")
            send("shutdown")
            process.wait(timeout=60)
            if process.returncode:
                raise RuntimeError(f"Editor shutdown failed with {process.returncode}")
            return output
        time.sleep(2)
    raise TimeoutError("Game export timed out")


def smoke(depot, root, frame_output=None):
    mac = sys.platform == "darwin"
    platform = "Mac" if mac else "Windows"
    install = root / "Steam Library"
    if mac:
        subprocess.run(["ditto", depot, install], check=True)
    else:
        shutil.copytree(depot, install)
    editor = install / ("Editor.app/Contents/MacOS/Editor" if mac else "Apps/Editor/Editor.exe")
    resources = editor.parent.parent / "Resources" if mac else editor.parent
    project = root / "Blank Project"
    shutil.copytree(resources / "ProjectTemplates/Blank", project)
    settings = project / ".Editor/ProjectSettings.json"
    settings.parent.mkdir(exist_ok=True)
    settings.write_text(json.dumps({"project.startupScene": STARTUP_SCENE,
                                    f"build.platform.{platform}.buildConfig": "Release"}))
    env = smoke_environment(root)
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    print(f"Opening the packaged {platform} editor with the Blank project.", flush=True)
    with subprocess.Popen([editor, "--project", project, "--debug-port", str(port),
                           "-logfile", root / "editor.log", "--start-unfocused"], env=env, cwd=root) as process:
        try:
            output = export(port, process, platform, project)
        finally:
            if process.poll() is None:
                process.kill()
    frame = run_game(output, root, env, mac)
    if frame_output is not None:
        frame_output.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(frame, frame_output)
    print(f"{platform} packaged editor, export and game frame capture passed")


def run_game(output, root, env, mac):
    if mac:
        bundle, = output.glob("*.app")
        content = bundle / "Contents/Resources"
        with (bundle / "Contents/Info.plist").open("rb") as info:
            game = bundle / "Contents/MacOS" / plistlib.load(info)["CFBundleExecutable"]
    else:
        content = output
    if not (content / "Assets/.assetmanifest").is_file():
        raise RuntimeError("Export is missing Assets/.assetmanifest, required for packaged mode")
    config = json.loads((content / "game.config").read_text(encoding="utf-8"))
    if config.get("startupScene") != STARTUP_SCENE:
        raise RuntimeError(f"Expected {STARTUP_SCENE} in game.config, got {config.get('startupScene')!r}")
    if not mac:
        if config.get("gameName") != "Blank Project":
            raise RuntimeError(f"Unexpected game name in game.config: {config.get('gameName')!r}")
        game = output / "Blank Project.exe"
        for binary in (game, output / "GameEngine.Scripts.native.dll"):
            if not binary.is_file():
                raise RuntimeError(f"Windows Release export is missing {binary.name}")

    # Screenshot warmup starts when the scene is ready. A fixed quit frame can expire while loading.
    frame = root / "player.png"
    print(f"Launching {game.name} and waiting for 90 ready frames.", flush=True)
    subprocess.run([game, "--screenshot", frame, "--windowed", "--start-unfocused", "--silent-audio"],
                   cwd=game.parent, env=dict(env, GE_SCREENSHOT_WARMUP_FRAMES="90"), check=True, timeout=600)
    png = frame.read_bytes() if frame.is_file() else b""
    if not png.startswith(b"\x89PNG\r\n\x1a\n") or not png.endswith(b"IEND\xaeB\x60\x82"):
        raise RuntimeError("Player did not capture a PNG after startup")
    if not mac:
        logs = list(player_logs(root))
        if logs:
            if not any(NATIVE_TICK in log.read_text(encoding="utf-8", errors="replace") for log in logs):
                raise RuntimeError("Player log does not confirm a successful NativeAOT script tick")
            print("Confirmed the first NativeAOT script tick.")
        else:
            print("NativeAOT DLL staged. No player log found to verify script execution.")
    return frame


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("depot", type=Path)
    parser.add_argument("--frame-output", type=Path, help="Keep the exported player's PNG at this path")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory).resolve()
        try:
            smoke(args.depot, root, args.frame_output)
        except Exception:
            print_diagnostics(root)
            raise
