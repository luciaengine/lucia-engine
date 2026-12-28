#!/usr/bin/env python3
"""Check or apply verbatim upstream updates from a dxu/wobble-fx/realistic-water or dxu/water-shader-lab checkout."""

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
    ("docs/waves.js", "upstream/waves.js"),
    ("docs/wave-grid.mjs", "upstream/wave-grid.mjs"),
    ("docs/wave-light.mjs", "upstream/wave-light.mjs"),
    ("docs/sheets.mjs", "upstream/sheets.mjs"),
    ("docs/spray.mjs", "upstream/spray.mjs"),
    ("docs/pond.mjs", "upstream/pond.mjs"),
    ("docs/sun.mjs", "upstream/sun.mjs"),
    ("docs/breakdown.mjs", "upstream/breakdown.mjs"),
    ("LICENSE", "upstream/LICENSE.txt"),
    ("docs/vendor/HASH-LICENSE.txt", "upstream/HASH-LICENSE.txt"),
]


def resolve_upstream_file(upstream: Path, rel: str) -> Path:
    direct = upstream / rel
    if direct.is_file():
        return direct
    if rel == "LICENSE":
        parent_lic = upstream.parent / "LICENSE"
        if parent_lic.is_file():
            return parent_lic
    return direct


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


def write_combined_license(upstream: Path) -> None:
    main_lic = resolve_upstream_file(upstream, "LICENSE").read_text(encoding="utf-8").strip()
    hash_lic = resolve_upstream_file(upstream, "docs/vendor/HASH-LICENSE.txt").read_text(encoding="utf-8").strip()
    combined = f"{main_lic}\n\n---\n\n{hash_lic}\n"
    for target in (
        PACKAGE_ROOT / "Licenses" / "LICENSE.txt",
        REPO_ROOT / "Licenses" / "WaterShaderLab-MIT.txt",
    ):
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(combined, encoding="utf-8")
        print(f"UPDATED: {target.relative_to(REPO_ROOT)}")


def check_sync(upstream: Path) -> int:
    drifted = 0
    for src_rel, dst_rel in SYNC_MAP:
        src = resolve_upstream_file(upstream, src_rel)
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
    print("Water Shader Lab vendored files are in sync with upstream.")
    return 0


def apply_sync(upstream: Path) -> int:
    for src_rel, _ in SYNC_MAP:
        src = resolve_upstream_file(upstream, src_rel)
        if not src.is_file():
            print(f"ERROR: missing upstream file {src}", file=sys.stderr)
            return 2

    for src_rel, dst_rel in SYNC_MAP:
        src = resolve_upstream_file(upstream, src_rel)
        dst = PACKAGE_ROOT / dst_rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
        print(f"COPIED: {src_rel} -> {dst_rel}")

    write_combined_license(upstream)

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
