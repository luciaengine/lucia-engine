#!/usr/bin/env python3
"""Check or apply verbatim upstream updates from an AllWeatherJS checkout."""

from __future__ import annotations

import argparse
import difflib
import re
import shutil
import subprocess
import sys
from pathlib import Path

PACKAGE_ROOT = Path(__file__).resolve().parent
REPO_ROOT = PACKAGE_ROOT.parent.parent
UPSTREAM_MD = PACKAGE_ROOT / "UPSTREAM.md"

SYNC_MAP = [
    ("src/precipitation-core.js", "upstream/precipitation-core.js"),
    ("src/precipitation.js", "upstream/precipitation.js"),
    ("src/runoff.js", "upstream/runoff.js"),
    ("src/rain-skin.js", "upstream/rain-skin.js"),
    ("LICENSE", "upstream/LICENSE.txt"),
]

EXTRA_LICENSE_COPIES = [
    PACKAGE_ROOT / "Licenses" / "LICENSE.txt",
    REPO_ROOT / "Licenses" / "AllWeatherJS.txt",
]


def read_commit(upstream: Path) -> str | None:
    try:
        out = subprocess.check_output(
            ["git", "-C", str(upstream), "rev-parse", "HEAD"],
            text=True,
            stderr=subprocess.DEVNULL,
        ).strip()
        return out or None
    except Exception:
        return None


def check_sync(upstream: Path) -> int:
    drifted = 0
    for src_rel, dst_rel in SYNC_MAP:
        src = upstream / src_rel
        dst = PACKAGE_ROOT / dst_rel
        if not src.is_file():
            print(f"MISSING upstream file: {src}")
            drifted += 1
            continue
        if not dst.is_file():
            print(f"MISSING vendored file: {dst}")
            drifted += 1
            continue
        src_text = src.read_text(encoding="utf-8")
        dst_text = dst.read_text(encoding="utf-8")
        if src_text != dst_text:
            print(f"DRIFTED: {dst_rel} vs {src_rel}")
            diff = difflib.unified_diff(
                dst_text.splitlines(),
                src_text.splitlines(),
                fromfile=f"vendored/{dst_rel}",
                tofile=f"upstream/{src_rel}",
                lineterm="",
                n=2,
            )
            for line in list(diff)[:40]:
                print("  " + line)
            drifted += 1
        else:
            print(f"OK: {dst_rel}")
    if drifted:
        print(f"{drifted} file(s) differ from upstream.")
        return 1
    print("AllWeatherJS vendored files are in sync with upstream.")
    return 0


def apply_sync(upstream: Path) -> int:
    for src_rel, _ in SYNC_MAP:
        src = upstream / src_rel
        if not src.is_file():
            print(f"ERROR: missing upstream file {src}", file=sys.stderr)
            return 2

    for src_rel, dst_rel in SYNC_MAP:
        src = upstream / src_rel
        dst = PACKAGE_ROOT / dst_rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
        print(f"COPIED: {src_rel} -> {dst_rel}")

    lic_src = upstream / "LICENSE"
    for target in EXTRA_LICENSE_COPIES:
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(lic_src, target)
        print(f"COPIED: LICENSE -> {target.relative_to(REPO_ROOT)}")

    commit = read_commit(upstream)
    if commit and UPSTREAM_MD.is_file():
        md = UPSTREAM_MD.read_text(encoding="utf-8")
        updated = re.sub(
            r"(\*\*Pinned commit:\*\*\s*`)[0-9a-f]{40}(`)",
            rf"\g<1>{commit}\g<2>",
            md,
        )
        if updated != md:
            UPSTREAM_MD.write_text(updated, encoding="utf-8")
            print(f"UPDATED: UPSTREAM.md pinned commit -> {commit}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", metavar="UPSTREAM_DIR", help="Verify vendored files match upstream")
    group.add_argument("--apply", metavar="UPSTREAM_DIR", help="Copy upstream files into this package")
    args = parser.parse_args()

    upstream = Path(args.check or args.apply).expanduser().resolve()
    if not upstream.is_dir():
        print(f"ERROR: upstream directory not found: {upstream}", file=sys.stderr)
        return 2
    return check_sync(upstream) if args.check else apply_sync(upstream)


if __name__ == "__main__":
    raise SystemExit(main())
