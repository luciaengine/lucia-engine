#!/usr/bin/env python3
"""Check or apply verbatim WGSL shader and license sync from jeantimex/Intertidal."""

import argparse
import hashlib
import shutil
import sys
from pathlib import Path

PACKAGE_ROOT = Path(__file__).resolve().parent
LOCAL_SHADERS = PACKAGE_ROOT / "Assets" / "Shaders"
LOCAL_LICENSE = PACKAGE_ROOT / "Licenses" / "Intertidal-MIT.txt"


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    h.update(path.read_bytes())
    return h.hexdigest()


def collect_files(root: Path, suffix: str) -> dict[Path, Path]:
    result: dict[Path, Path] = {}
    if not root.is_dir():
        return result
    for p in sorted(root.rglob(f"*{suffix}")):
        if p.is_file():
            result[p.relative_to(root)] = p
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", type=Path, help="Path to local Intertidal checkout to compare against")
    group.add_argument("--apply", type=Path, help="Path to local Intertidal checkout to copy from")
    args = parser.parse_args()

    upstream_root = (args.check or args.apply).resolve()
    upstream_shaders = upstream_root / "web" / "src" / "shaders"
    upstream_license = upstream_root / "LICENSE"

    if not upstream_shaders.is_dir():
        print(f"ERROR: Missing upstream shader dir: {upstream_shaders}", file=sys.stderr)
        return 2
    if not upstream_license.is_file():
        print(f"ERROR: Missing upstream LICENSE: {upstream_license}", file=sys.stderr)
        return 2

    up_files = collect_files(upstream_shaders, ".wgsl")
    loc_files = collect_files(LOCAL_SHADERS, ".wgsl")

    if args.apply is not None:
        if LOCAL_SHADERS.exists():
            shutil.rmtree(LOCAL_SHADERS)
        for rel, src in up_files.items():
            dst = LOCAL_SHADERS / rel
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(src, dst)
        LOCAL_LICENSE.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(upstream_license, LOCAL_LICENSE)
        print(f"Applied {len(up_files)} WGSL shaders and LICENSE from {upstream_root}")
        return 0

    diffs: list[str] = []
    for rel in sorted(set(up_files) | set(loc_files)):
        if rel not in loc_files:
            diffs.append(f"MISSING LOCAL: {rel}")
        elif rel not in up_files:
            diffs.append(f"EXTRA LOCAL:   {rel}")
        elif sha256(up_files[rel]) != sha256(loc_files[rel]):
            diffs.append(f"MODIFIED:      {rel}")

    if not LOCAL_LICENSE.is_file() or sha256(upstream_license) != sha256(LOCAL_LICENSE):
        diffs.append("MODIFIED:      Licenses/Intertidal-MIT.txt")

    if diffs:
        for line in diffs:
            print(line)
        print(f"FAILED: {len(diffs)} difference(s) found.", file=sys.stderr)
        return 1

    print(f"OK: {len(up_files)} WGSL shaders and LICENSE match {upstream_root} verbatim.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
