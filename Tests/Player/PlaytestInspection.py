"""Verify local inspection through the CLI against two real, headless Players."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
CLI = ROOT / "Tools/Scripts/lucia-playtest.py"
FIXTURE = ROOT / "Tests/ManagedTestAssemblies/Playtest"


def build_fixture(player, dotnet, root):
    bundle = player.parent.name == "MacOS" and player.parent.parent.name == "Contents"
    content = player.parent.parent / "Resources" if bundle else player.parent
    if (content / "game.config").exists():
        raise RuntimeError("Run this test against a built Player template without a staged game.config")
    managed = content / "Managed" if bundle else content
    shutil.copytree(FIXTURE, root / "game")
    subprocess.run([dotnet, "build", "Playtest.csproj", "-c", "Release", f"-p:PlayerManaged={managed}",
                    "-o", str(root / "scripts")], cwd=root / "game", check=True, timeout=120)


def query(*args, refused=False):
    result = subprocess.run([sys.executable, CLI, *args], capture_output=True, timeout=5)
    if refused:
        if result.returncode <= 0 or b"Traceback" in result.stderr:
            raise AssertionError(result)
        return
    result.check_returncode()
    return json.loads(result.stdout)


def listed(game):
    return {entry["pid"] for entry in query("list") if entry["game"] == game}


def wait_for(predicate, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.05)
    raise TimeoutError("Player did not reach the expected checkpoint")


@contextmanager
def launch(player, root, name, game, enabled, abrupt=False):
    work = root / name
    work.mkdir()
    config = dict(gameName=game, startupScene="Harbor.scene",
                  scriptAssemblyPath=(root / "scripts/GameEngine.Scripts.dll").as_posix())
    if enabled:
        config["playtestInspection"] = True
    (work / "game.config").write_text(json.dumps(config), encoding="utf-8")
    profile = str(work)
    env = dict(os.environ, HOME=profile, APPDATA=profile, LOCALAPPDATA=profile, XDG_DATA_HOME=profile,
               XDG_CACHE_HOME=profile, GE_PLAYTEST_PROBE=profile)
    if (Path.home() / ".dotnet/host").is_dir():
        env.setdefault("DOTNET_ROOT", str(Path.home() / ".dotnet"))
    args = [player, "--headless", "--fixed-fps", "30", "--quit-after", "3600", "--config",
            work / "game.config", "--asset-root", root / "game/Assets"]
    log = work / "output.log"
    with log.open("wb") as output:
        process = subprocess.Popen(args, cwd=work, env=env, stdout=output, stderr=output)
    endpoint = Path(f"/tmp/lucia-playtest-{os.geteuid()}/{process.pid}.sock") if os.name == "posix" else None
    identity = None
    try:
        ready = f"PROBE_READY enabled={enabled} accepted={enabled}".encode()
        wait_for(lambda: process.poll() is not None or b"PROBE_READY" in log.read_bytes(), 45)
        if process.poll() is not None or ready not in log.read_bytes():
            raise AssertionError(f"Expected {ready!r} from running Player")
        if endpoint and endpoint.is_socket() != enabled:
            raise AssertionError(f"Unexpected socket state for {endpoint}")
        if endpoint and enabled:
            identity = endpoint.lstat()
        yield process
        if process.poll() is not None:
            raise AssertionError(f"Player stopped early with {process.returncode}")
        if abrupt:
            process.kill()
            process.wait(timeout=10)
            query("state", "--pid", str(process.pid), refused=True)
            assert process.pid not in listed(game)
        else:
            (work / "stop").touch()
            if process.wait(timeout=20) != 0:
                raise AssertionError(f"Player exited with {process.returncode}")
            if endpoint and endpoint.exists():
                raise AssertionError(f"Player left {endpoint} on clean exit")
    except Exception:
        print(log.read_text(encoding="utf-8", errors="replace")[-4000:], file=sys.stderr)
        raise
    finally:
        if process.poll() is None:
            process.kill()
            process.wait()
        if identity and endpoint.is_socket() and os.path.samestat(identity, endpoint.lstat()):
            endpoint.unlink()


def inspect(player, root):
    game = f"Harbor {root.name}"
    with launch(player, root, "disabled", game, False) as disabled:
        assert not listed(game)
        query("state", "--pid", str(disabled.pid), refused=True)

    with launch(player, root, "first", game, True) as first:
        assert listed(game) == {first.pid}
        harbor = query("state", "--game", game)
        assert harbor["pid"] == first.pid and harbor["scene"] == "Harbor.scene", harbor
        assert harbor["camera"]["position"] == {"x": 1, "y": 4, "z": -12}, harbor
        assert not harbor["loading"] and not harbor["paused"] and harbor["entityCount"] >= 3, harbor
        fields = harbor["fields"]
        assert fields["room"] == "Pier" and fields["boat"] == "Skiff", harbor
        assert fields["character"] == "Lúa" and fields["country"] == "Chile", harbor
        wait_for(lambda: query("state", "--pid", str(first.pid))["fields"]["position"] != fields["position"], 5)

        with launch(player, root, "second", game, True, abrupt=True) as second:
            assert listed(game) == {first.pid, second.pid}
            query("state", "--game", game, refused=True)
            assert query("state", "--pid", str(second.pid))["pid"] == second.pid
        assert listed(game) == {first.pid}

        (root / "first/enter").touch()
        wait_for(lambda: query("state", "--game", game)["fields"].get("room") == "Pool", 15)
        cave = query("state", "--game", game)
        assert cave["scene"] == "Cave.scene" and cave["frame"] > harbor["frame"], cave
        assert cave["camera"]["position"] == {"x": 10, "y": 4, "z": -8}, cave
        assert cave["fields"]["cave"] == "Crystal" and "boat" not in cave["fields"], cave
        print(json.dumps([harbor, cave]))

    assert not listed(game)
    query("state", "--game", game, refused=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", required=True, type=Path)
    parser.add_argument("--dotnet", default="dotnet")
    options = parser.parse_args()
    executable = options.player.resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="playtest-") as directory:
        project = Path(directory).resolve()
        build_fixture(executable, options.dotnet, project)
        inspect(executable, project)
