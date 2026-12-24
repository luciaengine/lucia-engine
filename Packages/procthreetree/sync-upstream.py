#!/usr/bin/env python3
"""Check or apply verbatim upstream updates from a ProcThreeTree checkout and rebuild the JS bundle."""

from __future__ import annotations

import argparse
import difflib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

PACKAGE_ROOT = Path(__file__).resolve().parent
REPO_ROOT = PACKAGE_ROOT.parent.parent
UPSTREAM_ROOT = PACKAGE_ROOT / "upstream"
UPSTREAM_NATIVE_ROOT = PACKAGE_ROOT / "upstream-native"
UPSTREAM_MD = PACKAGE_ROOT / "UPSTREAM.md"
PACKAGE_JSON = PACKAGE_ROOT / "package.json"
BRIDGE_ENTRY = PACKAGE_ROOT / "Bridge" / "procthreetree-bridge.mjs"
BUNDLE_OUT = PACKAGE_ROOT / "Assets" / "Runtime" / "procthreetree.bundle.js"
MODEL_OUT = PACKAGE_ROOT / "Assets" / "Runtime" / "english.bin"

TREE_PROMPT_FILES = [
    "encoder.js",
    "recipe.js",
    "design.js",
    "settings.js",
    "english.bin",
    "LICENSE-2.0.txt",
    "NOTICE.md",
]

SINGLE_FILE_MAP = [
    ("LICENSE", "upstream/LICENSE"),
    ("package.json", "upstream/package.json"),
    ("docs/phenology/michigan-phenology.json", "upstream/docs/phenology/michigan-phenology.json"),
    ("editor/catalog.js", "upstream/editor/catalog.js"),
] + [
    (f"editor/tree-prompt/{name}", f"upstream/editor/tree-prompt/{name}")
    for name in TREE_PROMPT_FILES
]

EXTRA_LICENSE_COPIES = [
    ("upstream/LICENSE", PACKAGE_ROOT / "Licenses" / "LICENSE.txt"),
    ("upstream/LICENSE", REPO_ROOT / "Licenses" / "ProcThreeTree.txt"),
    ("upstream/editor/tree-prompt/LICENSE-2.0.txt", PACKAGE_ROOT / "Licenses" / "BERT-Tiny-Apache-2.0.txt"),
    ("upstream/editor/tree-prompt/NOTICE.md", PACKAGE_ROOT / "Licenses" / "BERT-Tiny-NOTICE.md"),
    ("upstream/src/studies/NOTICE.md", PACKAGE_ROOT / "Licenses" / "Studies-NOTICE.md"),
]

NATIVE_SINGLE_FILES = [
    "LICENSE",
    "README.md",
    "PORTING.md",
    "pbr/README.md",
]

NATIVE_SYNC_DIRS = [
    "include",
    "src",
    "pbr/include",
    "pbr/src",
]

NATIVE_LICENSE_COPIES = [
    ("upstream-native/LICENSE", PACKAGE_ROOT / "Licenses" / "TreeGenNative-MIT.txt"),
    ("upstream-native/LICENSE", REPO_ROOT / "Licenses" / "TreeGenNative.txt"),
]


def read_git_commit(upstream: Path) -> str | None:
    try:
        out = subprocess.check_output(
            ["git", "-C", str(upstream), "rev-parse", "HEAD"],
            text=True,
            stderr=subprocess.DEVNULL,
        ).strip()
        return out or None
    except Exception:
        return None


def read_upstream_version(upstream: Path) -> str | None:
    pkg = upstream / "package.json"
    if not pkg.is_file():
        return None
    import json
    try:
        return json.loads(pkg.read_text(encoding="utf-8")).get("version")
    except Exception:
        return None


def collect_src_pairs(upstream: Path) -> list[tuple[str, str]]:
    src_dir = upstream / "src"
    if not src_dir.is_dir():
        return []
    pairs: list[tuple[str, str]] = []
    for path in sorted(src_dir.rglob("*")):
        if path.is_file():
            rel = path.relative_to(upstream).as_posix()
            pairs.append((rel, f"upstream/{rel}"))
    return pairs


def collect_vendored_src_files() -> set[str]:
    src_dir = UPSTREAM_ROOT / "src"
    if not src_dir.is_dir():
        return set()
    return {
        path.relative_to(UPSTREAM_ROOT).as_posix()
        for path in src_dir.rglob("*")
        if path.is_file()
    }


def check_sync(upstream: Path) -> int:
    drifted = 0
    src_pairs = collect_src_pairs(upstream)
    upstream_src_rels = {src_rel for src_rel, _ in src_pairs}
    for extra in sorted(collect_vendored_src_files() - upstream_src_rels):
        print(f"EXTRA vendored file not in upstream: upstream/{extra}")
        drifted += 1

    for src_rel, dst_rel in SINGLE_FILE_MAP + src_pairs:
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
        src_bytes = src.read_bytes()
        dst_bytes = dst.read_bytes()
        if src_bytes != dst_bytes:
            print(f"DRIFTED: {dst_rel} vs {src_rel}")
            if not src_rel.endswith(".bin"):
                try:
                    diff = difflib.unified_diff(
                        dst_bytes.decode("utf-8").splitlines(),
                        src_bytes.decode("utf-8").splitlines(),
                        fromfile=f"vendored/{dst_rel}",
                        tofile=f"upstream/{src_rel}",
                        lineterm="",
                        n=2,
                    )
                    for line in list(diff)[:30]:
                        print("  " + line)
                except UnicodeDecodeError:
                    pass
            drifted += 1

    if drifted:
        print(f"{drifted} file(s) differ from upstream.")
        return 1
    print(f"ProcThreeTree vendored files ({len(SINGLE_FILE_MAP) + len(src_pairs)}) are in sync with upstream.")
    return 0


def find_esbuild() -> str:
    local = REPO_ROOT / "Apps" / "WebLibrary" / "ts" / "node_modules" / ".bin" / "esbuild"
    if local.is_file():
        return str(local)
    found = shutil.which("esbuild")
    if found:
        return found
    raise FileNotFoundError(
        "esbuild not found (checked Apps/WebLibrary/ts/node_modules/.bin/esbuild and PATH)"
    )


def find_three_root(upstream: Path) -> Path:
    candidates = [
        REPO_ROOT / "Apps" / "WebLibrary" / "ts" / "node_modules" / "three",
        upstream / "node_modules" / "three",
    ]
    for candidate in candidates:
        if (candidate / "build" / "three.module.js").is_file():
            return candidate
    raise FileNotFoundError(
        "three.js package not found (checked Apps/WebLibrary/ts/node_modules/three and upstream node_modules/three)"
    )


def build_bundle(upstream: Path) -> None:
    if not BRIDGE_ENTRY.is_file():
        print(f"SKIP bundle: bridge entry not yet present ({BRIDGE_ENTRY})")
        return
    esbuild = find_esbuild()
    three_root = find_three_root(upstream)
    BUNDLE_OUT.parent.mkdir(parents=True, exist_ok=True)

    # Copy Three.js license alongside package licenses.
    three_lic = three_root / "LICENSE"
    if three_lic.is_file():
        dst_lic = PACKAGE_ROOT / "Licenses" / "ThreeJS-MIT.txt"
        dst_lic.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(three_lic, dst_lic)
        print(f"COPIED: {three_lic} -> {dst_lic.relative_to(REPO_ROOT)}")

    env = os.environ.copy()
    node_modules = three_root.parent
    existing_node_path = env.get("NODE_PATH", "")
    env["NODE_PATH"] = f"{node_modules}{os.pathsep}{existing_node_path}" if existing_node_path else str(node_modules)

    cmd = [
        esbuild,
        str(BRIDGE_ENTRY),
        "--bundle",
        "--format=iife",
        "--platform=neutral",
        "--target=es2022",
        "--minify",
        "--main-fields=module,main",
        '--define:import.meta.url="file:///procthreetree"',
        f"--alias:three={three_root / 'build' / 'three.module.js'}",
        f"--alias:three/addons={three_root / 'examples' / 'jsm'}",
        f"--outfile={BUNDLE_OUT}",
    ]
    print("BUNDLING:", " ".join(cmd))
    subprocess.run(cmd, env=env, check=True)
    size_mb = BUNDLE_OUT.stat().st_size / (1024.0 * 1024.0)
    print(f"BUILT: {BUNDLE_OUT.relative_to(REPO_ROOT)} ({size_mb:.2f} MiB)")


def apply_sync(upstream: Path, bundle_only: bool) -> int:
    if bundle_only:
        build_bundle(upstream)
        return 0

    src_pairs = collect_src_pairs(upstream)
    if not src_pairs:
        print(f"ERROR: no upstream src/ directory in {upstream}", file=sys.stderr)
        return 2

    for src_rel, _ in SINGLE_FILE_MAP:
        src = upstream / src_rel
        if not src.is_file():
            print(f"ERROR: missing upstream file {src}", file=sys.stderr)
            return 2

    # Remove stale files under upstream/src that were deleted upstream.
    upstream_src_rels = {src_rel for src_rel, _ in src_pairs}
    for extra in sorted(collect_vendored_src_files() - upstream_src_rels):
        target = UPSTREAM_ROOT / extra
        target.unlink()
        print(f"REMOVED stale: upstream/{extra}")

    for src_rel, dst_rel in SINGLE_FILE_MAP + src_pairs:
        src = upstream / src_rel
        dst = PACKAGE_ROOT / dst_rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
    print(f"COPIED: {len(SINGLE_FILE_MAP) + len(src_pairs)} verbatim upstream file(s)")

    # Copy english.bin to Runtime assets.
    MODEL_OUT.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(PACKAGE_ROOT / "upstream/editor/tree-prompt/english.bin", MODEL_OUT)
    print(f"COPIED: upstream/editor/tree-prompt/english.bin -> {MODEL_OUT.relative_to(REPO_ROOT)}")

    for rel_src, dst_path in EXTRA_LICENSE_COPIES:
        src_path = PACKAGE_ROOT / rel_src
        if src_path.is_file():
            dst_path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src_path, dst_path)
            print(f"COPIED: {rel_src} -> {dst_path.relative_to(REPO_ROOT)}")

    commit = read_git_commit(upstream)
    version = read_upstream_version(upstream)
    if UPSTREAM_MD.is_file():
        md = UPSTREAM_MD.read_text(encoding="utf-8")
        if commit:
            md = re.sub(
                r"(\*\*Pinned commit:\*\*\s*`)[0-9a-f]{40}(`)",
                rf"\g<1>{commit}\g<2>",
                md,
            )
        if version:
            md = re.sub(
                r"(\*\*Upstream version:\*\*\s*`)[^`]+(`)",
                rf"\g<1>{version}\g<2>",
                md,
            )
        UPSTREAM_MD.write_text(md, encoding="utf-8")
        print(f"UPDATED: UPSTREAM.md (version={version}, commit={commit})")

    if version and PACKAGE_JSON.is_file():
        text = PACKAGE_JSON.read_text(encoding="utf-8")
        updated = re.sub(
            r'("version"\s*:\s*")[^"]+(")',
            rf'\g<1>{version}\g<2>',
            text,
            count=1,
        )
        if updated != text:
            PACKAGE_JSON.write_text(updated, encoding="utf-8")
            print(f"UPDATED: package.json version -> {version}")

    build_bundle(upstream)
    return 0


def collect_native_pairs(upstream: Path) -> list[tuple[str, str]]:
    pairs: list[tuple[str, str]] = [(rel, f"upstream-native/{rel}") for rel in NATIVE_SINGLE_FILES]
    for sub in NATIVE_SYNC_DIRS:
        sub_dir = upstream / sub
        if not sub_dir.is_dir():
            continue
        for path in sorted(sub_dir.rglob("*")):
            if path.is_file():
                rel = path.relative_to(upstream).as_posix()
                pairs.append((rel, f"upstream-native/{rel}"))
    return pairs


def collect_vendored_native_files() -> set[str]:
    out: set[str] = set()
    for sub in NATIVE_SYNC_DIRS:
        sub_dir = UPSTREAM_NATIVE_ROOT / sub
        if not sub_dir.is_dir():
            continue
        for path in sub_dir.rglob("*"):
            if path.is_file():
                out.add(path.relative_to(UPSTREAM_NATIVE_ROOT).as_posix())
    return out


def check_native_sync(upstream: Path) -> int:
    drifted = 0
    pairs = collect_native_pairs(upstream)
    upstream_dir_rels = {
        src_rel
        for src_rel, _ in pairs
        if src_rel not in NATIVE_SINGLE_FILES
    }
    for extra in sorted(collect_vendored_native_files() - upstream_dir_rels):
        print(f"EXTRA vendored native file not in upstream: upstream-native/{extra}")
        drifted += 1

    for src_rel, dst_rel in pairs:
        src = upstream / src_rel
        dst = PACKAGE_ROOT / dst_rel
        if not src.is_file():
            print(f"MISSING upstream native file: {src}")
            drifted += 1
            continue
        if not dst.is_file():
            print(f"MISSING vendored native file: {dst}")
            drifted += 1
            continue
        src_bytes = src.read_bytes()
        dst_bytes = dst.read_bytes()
        if src_bytes != dst_bytes:
            print(f"DRIFTED: {dst_rel} vs {src_rel}")
            try:
                diff = difflib.unified_diff(
                    dst_bytes.decode("utf-8").splitlines(),
                    src_bytes.decode("utf-8").splitlines(),
                    fromfile=f"vendored/{dst_rel}",
                    tofile=f"upstream-native/{src_rel}",
                    lineterm="",
                    n=2,
                )
                for line in list(diff)[:30]:
                    print("  " + line)
            except UnicodeDecodeError:
                pass
            drifted += 1

    if drifted:
        print(f"{drifted} native file(s) differ from upstream.")
        return 1
    print(f"treegen-native vendored files ({len(pairs)}) are in sync with upstream.")
    return 0


def apply_native_sync(upstream: Path) -> int:
    for sub in NATIVE_SYNC_DIRS:
        if not (upstream / sub).is_dir():
            print(f"ERROR: missing upstream native directory {upstream / sub}", file=sys.stderr)
            return 2
    for rel in NATIVE_SINGLE_FILES:
        if not (upstream / rel).is_file():
            print(f"ERROR: missing upstream native file {upstream / rel}", file=sys.stderr)
            return 2

    pairs = collect_native_pairs(upstream)
    upstream_dir_rels = {
        src_rel
        for src_rel, _ in pairs
        if src_rel not in NATIVE_SINGLE_FILES
    }
    for extra in sorted(collect_vendored_native_files() - upstream_dir_rels):
        target = UPSTREAM_NATIVE_ROOT / extra
        target.unlink()
        print(f"REMOVED stale native: upstream-native/{extra}")

    for src_rel, dst_rel in pairs:
        src = upstream / src_rel
        dst = PACKAGE_ROOT / dst_rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
    print(f"COPIED: {len(pairs)} verbatim treegen-native file(s)")

    for rel_src, dst_path in NATIVE_LICENSE_COPIES:
        src_path = PACKAGE_ROOT / rel_src
        if src_path.is_file():
            dst_path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(src_path, dst_path)
            print(f"COPIED: {rel_src} -> {dst_path.relative_to(REPO_ROOT)}")

    commit = read_git_commit(upstream)
    if UPSTREAM_MD.is_file() and commit:
        md = UPSTREAM_MD.read_text(encoding="utf-8")
        md = re.sub(
            r"(\*\*Pinned native commit:\*\*\s*`)[0-9a-f]{40}(`)",
            rf"\g<1>{commit}\g<2>",
            md,
        )
        UPSTREAM_MD.write_text(md, encoding="utf-8")
        print(f"UPDATED: UPSTREAM.md (native commit={commit})")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", metavar="UPSTREAM_DIR", help="Verify vendored ProcThreeTree JS files match upstream")
    group.add_argument("--apply", metavar="UPSTREAM_DIR", help="Copy ProcThreeTree JS files into this package and rebuild bundle")
    group.add_argument("--bundle", metavar="UPSTREAM_DIR", help="Rebuild Assets/Runtime/procthreetree.bundle.js without re-copying upstream")
    group.add_argument("--check-native", metavar="UPSTREAM_NATIVE_DIR", help="Verify vendored treegen-native C++ files match upstream")
    group.add_argument("--apply-native", metavar="UPSTREAM_NATIVE_DIR", help="Copy treegen-native C++ files into this package")
    args = parser.parse_args()

    target = args.check or args.apply or args.bundle or args.check_native or args.apply_native
    upstream = Path(target).expanduser().resolve()
    if not upstream.is_dir():
        print(f"ERROR: upstream directory not found: {upstream}", file=sys.stderr)
        return 2
    if args.check:
        return check_sync(upstream)
    if args.check_native:
        return check_native_sync(upstream)
    if args.apply_native:
        return apply_native_sync(upstream)
    return apply_sync(upstream, bundle_only=bool(args.bundle))


if __name__ == "__main__":
    raise SystemExit(main())
