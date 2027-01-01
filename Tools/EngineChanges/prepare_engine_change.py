#!/usr/bin/env python3
"""Prepare a private editor or engine change from a reviewed Lucia request."""

import argparse
import hashlib
import json
import os
import subprocess
import sys
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def text(value, limit):
    return isinstance(value, str) and value.strip() and "\0" not in value and len(value.encode()) <= limit


def unique_object(pairs):
    result = dict(pairs)
    require(len(result) == len(pairs), "Duplicate field in creator journal.")
    return result


def read_request(project, intent_id):
    journal = project / ".lucia" / "creator-session" / "session.jsonl"
    require(journal.resolve(strict=True) == journal and journal.is_file(), "Expected a local creator journal.")
    latest = None
    with journal.open(encoding="utf-8") as file:
        for line in file:
            require(line.endswith("\n"), "Incomplete journal write. Retry after the editor finishes saving.")
            if line == "\n":
                continue
            record = json.loads(line, object_pairs_hook=unique_object)
            require(isinstance(record, dict) and isinstance(record.get("type"), str), "Malformed journal record.")
            if record["type"] != "intent":
                continue
            intent = record.get("intent")
            require(isinstance(intent, dict) and text(intent.get("intentId"), 256), "Malformed creator intent.")
            if intent["intentId"] == intent_id:
                latest = intent

    require(latest is not None, "No matching creator request.")
    require(latest.get("decision") == "accepted" and latest.get("active") is True,
            "The latest request must be accepted in the editor.")
    require(latest.get("kind") in ("editor_ui", "engine_feature"), "Choose an editor UI or engine feature request.")
    checks = latest.get("acceptanceCriteria")
    revision = latest.get("createdAtRevision")
    require(text(latest.get("summary"), 300) and isinstance(checks, list) and len(checks) <= 6
            and all(text(check, 200) for check in checks) and type(revision) is int and 0 <= revision < 2**64,
            "Incomplete request or malformed acceptance criteria.")
    return {key: latest[key] for key in ("intentId", "kind", "summary", "acceptanceCriteria", "createdAtRevision")}


def git(root, *args, data=b""):
    # Never inherit a caller's index or redirect git operations to a different checkout.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env.update(GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL=os.devnull, GIT_NO_LAZY_FETCH="1")
    cmd = ["git", "-c", "core.hooksPath=" + os.devnull, "-c", "core.fsmonitor=false",
           "-c", "submodule.recurse=false", "-C", str(root), *args]
    result = subprocess.run(cmd, input=data, capture_output=True, env=env)
    if result.returncode:
        raise ValueError(result.stderr.decode(errors="replace").strip() or "Git refused the operation.")
    return result.stdout.decode(errors="replace").rstrip("\r\n")


def repository(root):
    require(Path(git(root, "rev-parse", "--show-toplevel")).resolve() == root,
            "Supply the root of a Git checkout.")
    return (root / git(root, "rev-parse", "--git-common-dir")).resolve(strict=True)


def request_folder(args):
    workspace = args.workspace.resolve()
    identity = [str(args.engine.resolve()), str(args.project.resolve()), args.intent_id]
    key = hashlib.sha256(json.dumps(identity).encode()).hexdigest()[:24]
    return workspace / key


def expected_request(args):
    project = args.project.resolve(strict=True)
    engine = args.engine.resolve(strict=True)
    folder = request_folder(args)
    workspace = folder.parent
    require(not workspace.is_relative_to(engine) and not workspace.is_relative_to(project),
            "Use a separate workspace outside the engine and the game.")
    require(not any((parent / ".git").exists() for parent in (workspace, *workspace.parents)),
            "Choose a workspace outside existing Git checkouts.")
    request = read_request(project, args.intent_id)
    base = git(engine, "rev-parse", "--verify", "HEAD^{commit}")
    return dict(request, project=str(project), engine=str(engine), checkout=str(folder / "checkout"),
                branch="engine-change/" + folder.name, baseSha=base)


def verify_checkout(expected):
    engine = Path(expected["engine"])
    checkout = Path(expected["checkout"])
    receipt = checkout.parent / "request.json"
    branch = expected["branch"]
    require(receipt.resolve(strict=True) == receipt and receipt.is_file()
            and json.loads(receipt.read_bytes(), object_pairs_hook=unique_object) == expected,
            "The request or base changed. Review the existing checkout before starting a new request.")
    owner = git(engine, "for-each-ref", "--format=%(worktreepath)", "refs/heads/" + branch)
    require(owner and Path(owner).resolve() == checkout and checkout.resolve() == checkout
            and repository(checkout) == repository(engine)
            and git(checkout, "symbolic-ref", "HEAD") == "refs/heads/" + branch
            and git(checkout, "rev-parse", "HEAD") == expected["baseSha"], "Checkout ownership or base changed.")


def prepare(args):
    expected = expected_request(args)
    engine = Path(expected["engine"])
    repository(engine)
    patch = args.patch.read_bytes() if args.patch is not None else None
    checkout = Path(expected["checkout"])
    folder = checkout.parent
    receipt = folder / "request.json"
    folder.mkdir(parents=True, exist_ok=True)
    require(folder.resolve() == folder, "Unexpected workspace link.")
    lock = folder / "busy"
    lock.mkdir()
    try:
        if not receipt.exists():
            require(not receipt.is_symlink() and not checkout.exists() and not checkout.is_symlink(),
                    "Unrecognized checkout. Nothing changed.")
            git(engine, "worktree", "add", "-b", expected["branch"], str(checkout), expected["baseSha"])
            with receipt.open("x", encoding="utf-8") as file:
                json.dump(expected, file)
        verify_checkout(expected)

        status = "none"
        if patch is not None:
            marker = folder / "patch.sha256"
            digest = hashlib.sha256(patch).hexdigest()
            require(expected_request(args) == expected, "Request changed while preparing the checkout.")
            if marker.exists():
                require(not marker.is_symlink() and marker.read_text() == digest,
                        "Another patch is recorded for this request. Keep the existing work.")
                git(checkout, "apply", "--reverse", "--check", data=patch)
                status = "already_applied"
            else:
                require(not git(checkout, "status", "--porcelain", "--untracked-files=normal"),
                        "Checkout has local work. Review it before applying a patch.")
                git(checkout, "apply", "--check", data=patch)
                git(checkout, "apply", data=patch)
                with marker.open("x") as file:
                    file.write(digest)
                status = "applied"
        return dict(expected, patchStatus=status)
    finally:
        lock.rmdir()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True, help="Trusted local engine Git checkout root.")
    parser.add_argument("--project", type=Path, required=True, help="Lucia game project root.")
    parser.add_argument("--intent-id", required=True, help="Accepted creator intent ID.")
    parser.add_argument("--workspace", type=Path, required=True, help="Separate local worktree parent.")
    parser.add_argument("--patch", type=Path, help="Explicit local Git diff to apply only in the new checkout.")
    try:
        result = prepare(parser.parse_args())
    except (OSError, ValueError, RuntimeError) as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 2
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
