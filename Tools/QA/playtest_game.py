#!/usr/bin/env python3
"""Replay reviewed project encounters on a staged copy of a desktop game.

A single invocation shares one private profile across all its launches. Each
invocation gets a fresh profile. This command never changes the active build.
"""

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile

if __package__:
    from . import candidate_playtest_guard as guard
    from .player_guard_runner import count_log_errors
else:
    import candidate_playtest_guard as guard
    from player_guard_runner import count_log_errors


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _integer(value, expected):
    return type(value) is int and value == expected


def _triple(value):
    return isinstance(value, list) and len(value) == 3 and all(guard.valid_number(v) for v in value)


def _check_steps(steps, headless):
    _require(isinstance(steps, list) and 1 <= len(steps) <= 64, "Expected 1 to 64 steps.")
    checked = 0
    last_input = last_check = -1
    for index, step in enumerate(steps):
        _require(isinstance(step, dict), f"Invalid step {index + 1}.")
        action = step.get("action")
        if action in ("click", "expect_text") and headless:
            raise ValueError("A HUD playtest requires a rendered game.")
        if action in ("press", "click", "gamepad"):
            if action == "gamepad":
                _require(type(step.get("player")) is int and 1 <= step["player"] <= 4
                         and step.get("button") in ("A", "B", "X", "Y", "LeftBumper", "RightBumper",
                                                    "DpadUp", "DpadDown", "DpadLeft", "DpadRight"),
                         f"Invalid controller input at step {index + 1}.")
            last_input = index
        elif action in ("expect_movement", "expect_position", "expect_entity", "expect_text"):
            checked += 1
            last_check = index
        elif action != "wait":
            raise ValueError(f"Unknown action at step {index + 1}.")
    _require(last_check > last_input, "Include a check after the last input.")
    return checked


def _matches(step, observed, elapsed):
    action = step["action"]
    if action == "click":
        return isinstance(observed, str)
    if action == "gamepad":
        return (isinstance(observed, dict) and _integer(observed.get("player"), step["player"])
                and observed.get("button") == step["button"])
    if action == "press":
        return observed == step["key"]
    if action == "wait":
        return _integer(observed, elapsed) and elapsed >= step["updates"]
    if action == "expect_entity":
        return _integer(observed, step.get("count", 1))
    if action == "expect_text":
        return observed == step["value"]
    if not isinstance(observed, dict) or not observed.get("entityId"):
        return False
    meters = observed.get("meters")
    if not guard.valid_number(meters) or meters < 0:
        return False
    if action == "expect_movement":
        return elapsed >= 2 and meters >= step["minDistance"] > 0
    position = observed.get("position")
    if not _triple(position) or not _triple(step.get("position")):
        return False
    actual = math.dist(position, step["position"])
    return math.isclose(actual, meters, abs_tol=1e-8) and actual <= step["tolerance"]


def validate_receipt(data, steps, digest, *, headless):
    """Check individual outcomes, their ordering, and the exact plan that ran."""
    count = _check_steps(steps, headless)
    _require(isinstance(data, dict) and _integer(data.get("schemaVersion"), 1), "Invalid Player report.")
    _require(data.get("planSha256") == digest, "The Player ran another plan.")
    _require(data.get("passed") is True and _integer(data.get("gameExitCode"), 0),
             data.get("reason") or "The game did not pass.")
    _require("failedStep" not in data and not data.get("reason"), "Conflicting pass and failure records.")
    _require(data.get("headless") is headless and (not headless or data.get("fixedFps") == 60),
             "Wrong Player mode or fixed update rate.")
    events = data.get("events")
    _require(_integer(data.get("stepsCompleted"), len(steps)) and _integer(data.get("checksPassed"), count)
             and isinstance(events, list) and len(events) == len(steps), "Missing checks or events.")
    previous = 0
    for index, (step, event) in enumerate(zip(steps, events)):
        _require(isinstance(event, dict) and event.get("step") == step, f"Unexpected step {index + 1}.")
        tick = event.get("update")
        delay = 2 if index and steps[index - 1]["action"] in ("press", "gamepad") else 1
        _require(type(tick) is int and tick - previous >= delay, f"Bad update order at step {index + 1}.")
        _require(_matches(step, event.get("observed"), tick - previous),
                 f"The observation does not match step {index + 1}.")
        previous = tick
    _require(_integer(data.get("playUpdates"), previous), "Wrong final update number.")


def _freeze(paths, headless):
    plans = []
    for path in paths:
        path = Path(path)
        _require(not path.is_symlink() and path.is_file() and 0 < path.stat().st_size <= 256 * 1024,
                 "Use an ordinary playtest file of at most 256 KiB.")
        raw = path.read_bytes()
        plan = json.loads(raw)
        _require(isinstance(plan, dict), f"Expected a JSON object in {path}.")
        _check_steps(plan.get("steps"), headless)
        plans.append((path.name, raw, plan["steps"], hashlib.sha256(raw).hexdigest()))
    _require(plans, "Specify one or more plans in launch order.")
    return plans


def _private_profile(directory):
    home = directory / "Home"
    home.mkdir()
    return dict(os.environ, HOME=str(home), CFFIXED_USER_HOME=str(home),
                APPDATA=str(home), LOCALAPPDATA=str(home), XDG_DATA_HOME=str(home / "Data"),
                XDG_CACHE_HOME=str(home / "Cache"), XDG_CONFIG_HOME=str(home / "Config"),
                LLVM_PROFILE_FILE=str(directory / "%p.profraw"))


def run_game(store_dir, source, player, paths, *, headless=False, capture=False, expected_digest=None):
    """Stage once, then start a new process for each plan in order."""
    _require(not (capture and headless), "A screenshot needs a rendered game.")
    plans = _freeze(paths, headless)
    source = Path(source).absolute()
    player = Path(player).resolve(strict=True)
    _require(player.is_file() and player.is_relative_to(source.resolve()), "Use the Player inside the supplied build.")
    store = guard.CandidateStore(Path(store_dir).absolute())
    manifest = store.stage_candidate(source)
    digest = manifest["artifactDigest"]
    _require(expected_digest is None or digest == expected_digest, "The game differs from the reviewed build.")
    target = store.candidate_dir(digest)
    executable = target / player.relative_to(source.resolve())
    _require(executable.is_file() and not executable.is_symlink(), "Missing Player in staged game.")
    root = store.root_dir / "runs"
    root.mkdir(exist_ok=True, parents=True)
    directory = Path(tempfile.mkdtemp(dir=root, prefix="game-")).resolve()
    env = _private_profile(directory)
    result = {"schemaVersion": 1, "directory": str(directory), "artifactDigest": digest,
              "playerSha256": guard._sha256_file(executable), "headless": headless, "checksPassed": 0,
              "passed": False, "encounters": []}
    try:
        for index, (name, raw, steps, sha) in enumerate(plans, 1):
            stem = directory / f"{index:02}"
            plan = stem.with_suffix(".plan.json")
            report = stem.with_suffix(".report.json")
            log = stem.with_suffix(".log")
            shot = stem.with_suffix(".png")
            row = {"plan": name, "planSha256": sha, "passed": False, "log": log.name}
            result["encounters"].append(row)
            with plan.open("xb") as file:
                file.write(raw)
            command = [str(executable), "--start-unfocused", "--silent-audio",
                       "--playtest", str(plan), "--playtest-output", str(report)]
            if headless:
                command += ["--headless", "--unpaced", "--fixed-fps", "60"]
            if capture:
                command += ["--screenshot", str(shot)]
            _require(not report.exists() and not report.is_symlink() and not shot.exists() and not shot.is_symlink(),
                     "Outputs must be fresh.")
            with log.open("xb") as stdout:
                process = subprocess.run(command, cwd=directory, env=env, stdout=stdout,
                                         stderr=subprocess.STDOUT, timeout=180)
            row.update(exitCode=process.returncode, errorCount=count_log_errors(log.read_text(errors="replace")))
            intact, problems = store.verify_manifest(digest)
            _require(intact, "Staged build changed. " + " ".join(problems[:3]))
            _require(guard._sha256_file(plan) == sha, "Playtest file changed during the run.")
            _require(report.is_file() and not report.is_symlink() and report.stat().st_size <= 1024 * 1024,
                     "No valid new Player report.")
            data = json.loads(report.read_bytes())
            row.update(report=report.name, reportSha256=guard._sha256_file(report))
            if isinstance(data, dict) and "failedStep" in data:
                result.update(failedStep=data["failedStep"], observed=data.get("observed"))
            validate_receipt(data, steps, sha, headless=headless)
            _require(process.returncode == 0 and not row["errorCount"], "Player exited with errors. Check the log.")
            if capture:
                _require(shot.is_file() and not shot.is_symlink() and shot.stat().st_size > 32,
                         "Missing gameplay screenshot.")
                with shot.open("rb") as file:
                    _require(file.read(8) == b"\x89PNG\r\n\x1a\n", "Unexpected screenshot format.")
                row.update(screenshot=shot.name, screenshotSha256=guard._sha256_file(shot))
            row.update(passed=True, stepsCompleted=len(steps), checksPassed=data["checksPassed"])
            result["checksPassed"] += data["checksPassed"]
        result["passed"] = True
    except (ValueError, KeyError, TypeError, OSError, subprocess.TimeoutExpired) as exc:
        result.update(reason=str(exc), failedLaunch=index)
    guard._atomic_write_json(directory / "summary.json", result)
    return result

def main(argv=None):
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--store", required=True, type=Path, help="Local candidate and results folder")
    cli.add_argument("--source", required=True, type=Path, help="Build folder containing the game")
    cli.add_argument("--player", required=True, type=Path, help="Executable inside that build")
    cli.add_argument("--plan", required=True, type=Path, action="append", help="Repeat in launch order")
    cli.add_argument("--expected-digest", help="Require a specific reviewed artifact digest")
    mode = cli.add_mutually_exclusive_group()
    mode.add_argument("--headless", action="store_true", help="Use fixed 60 Hz simulation and world checks")
    mode.add_argument("--capture", action="store_true", help="Read back the final frame of each encounter")
    options = cli.parse_args(argv)
    try:
        result = run_game(options.store, options.source, options.player, options.plan,
                          headless=options.headless, capture=options.capture,
                          expected_digest=options.expected_digest)
    except (OSError, ValueError) as exc:
        print(str(exc), file=sys.stderr)
        return 2
    print(json.dumps(result, indent=2))
    return 0 if result["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
