#!/usr/bin/env python3
"""Sign, notarize, and verify macOS release artifacts for Lucia Engine.

Subcommands:
  sign      Validates that Contents/MacOS/ contains Mach-O binaries only, then
            signs Mach-O binaries and bundles inside-out (no --deep) with
            Hardened Runtime and secure timestamps so non-code resources stay
            sealed in Contents/_CodeSignature/CodeResources without relying on
            macOS extended attributes.
  notarize  Submits staged macOS app bundles (and Tools/) to Apple's Notary
            Service via xcrun notarytool, fetches the log on failure, and
            staples accepted tickets to every top-level .app bundle.
  verify    Strictly verifies code signatures, and optionally enforces
            Developer ID Application + timestamp + Hardened Runtime and
            notarization/Gatekeeper acceptance.
"""

from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import time
from typing import Iterable


BUNDLE_SUFFIXES = (".app", ".framework", ".xpc", ".appex", ".bundle")
CORECLR_APP_BUNDLES = frozenset({"Editor.app", "Player.app"})
CORECLR_STANDALONE_EXECUTABLES = frozenset({"GameEngine.CompileServerHost", "createdump"})
MACHO_MAGICS = frozenset(
    {
        b"\xfe\xed\xfa\xce",  # MH_MAGIC
        b"\xce\xfa\xed\xfe",  # MH_CIGAM
        b"\xfe\xed\xfa\xcf",  # MH_MAGIC_64
        b"\xcf\xfa\xed\xfe",  # MH_CIGAM_64
        b"\xca\xfe\xba\xbe",  # FAT_MAGIC
        b"\xbe\xba\xfe\xca",  # FAT_CIGAM
        b"\xca\xfe\xba\xbf",  # FAT_MAGIC_64
        b"\xbf\xba\xfe\xca",  # FAT_CIGAM_64
    }
)


def default_entitlements_path() -> Path | None:
    repo_root = Path(__file__).resolve().parents[2]
    candidate = repo_root / "Apps" / "Editor" / "cmake" / "EditorCoreClr.entitlements"
    return candidate if candidate.is_file() else None


def is_macho_file(path: Path) -> bool:
    if path.is_symlink() or not path.is_file():
        return False
    try:
        with path.open("rb") as handle:
            magic = handle.read(4)
    except OSError:
        return False
    return magic in MACHO_MAGICS


def _is_bundle_dir(path: Path) -> bool:
    return path.is_dir() and not path.is_symlink() and path.name.endswith(BUNDLE_SUFFIXES)


def _bundle_info_plist(bundle: Path) -> Path | None:
    candidates: list[Path] = [
        bundle / "Contents" / "Info.plist",
        bundle / "Resources" / "Info.plist",
    ]
    versions_dir = bundle / "Versions"
    if versions_dir.is_dir() and not versions_dir.is_symlink():
        current = versions_dir / "Current"
        if current.exists():
            candidates.insert(0, current / "Resources" / "Info.plist")
        for child in sorted(versions_dir.iterdir()):
            if child.is_dir() and not child.is_symlink():
                candidates.append(child / "Resources" / "Info.plist")
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    return None


def _bundle_main_executable(bundle: Path) -> Path | None:
    info_plist = _bundle_info_plist(bundle)
    if info_plist is None:
        return None
    try:
        with info_plist.open("rb") as handle:
            data = plistlib.load(handle)
    except Exception:
        return None
    exe_name = data.get("CFBundleExecutable")
    if not isinstance(exe_name, str) or not exe_name:
        return None

    candidates: list[Path] = [
        bundle / "Contents" / "MacOS" / exe_name,
        bundle / exe_name,
    ]
    versions_dir = bundle / "Versions"
    if versions_dir.is_dir() and not versions_dir.is_symlink():
        current = versions_dir / "Current"
        if current.exists():
            candidates.insert(0, current / exe_name)
        for child in sorted(versions_dir.iterdir()):
            if child.is_dir() and not child.is_symlink():
                candidates.append(child / exe_name)

    for candidate in candidates:
        if candidate.exists() and not candidate.is_symlink() and candidate.is_file():
            return candidate.resolve()
        if candidate.is_symlink():
            resolved = candidate.resolve()
            if resolved.is_file():
                return resolved
    return None


def discover_top_level_apps(root: Path) -> list[Path]:
    if not root.is_dir():
        raise FileNotFoundError(f"Root directory not found: {root}")
    apps = [
        child
        for child in sorted(root.iterdir())
        if child.name.endswith(".app") and child.is_dir() and not child.is_symlink()
    ]
    return apps


def _require_app_executables(apps: list[Path]) -> None:
    for app in apps:
        main_exe = _bundle_main_executable(app)
        if main_exe is None or not is_macho_file(main_exe):
            raise RuntimeError(f"{app} is missing its CFBundleExecutable Mach-O binary")


def _require_code_only_macos_dir(apps: list[Path]) -> None:
    """Reject non-Mach-O regular files inside Contents/MacOS/.

    macOS codesign stores signatures for non-Mach-O files under Contents/MacOS/
    in extended attributes (com.apple.cs.*), which tar, Linux, and SteamPipe
    strip. Non-code files must live under Contents/Resources/ so they are
    sealed in Contents/_CodeSignature/CodeResources instead.
    """
    for app in apps:
        macos_dir = app / "Contents" / "MacOS"
        if not macos_dir.is_dir():
            continue
        for dirpath, dirnames, filenames in os.walk(macos_dir, followlinks=False):
            current = Path(dirpath)
            dirnames[:] = sorted(d for d in dirnames if not (current / d).is_symlink())
            for fname in sorted(filenames):
                fpath = current / fname
                if fpath.is_symlink() or not fpath.is_file():
                    continue
                if not is_macho_file(fpath):
                    raise RuntimeError(
                        f"{app} has a non-Mach-O file inside Contents/MacOS/: {fpath.relative_to(app)}. "
                        "Move non-code files to Contents/Resources/ so signatures survive tar/SteamPipe."
                    )


def discover_signing_targets(root: Path) -> tuple[list[tuple[str, Path]], list[Path]]:
    """Return (ordered inside-out targets, top-level .app bundles).

    Each item in the ordered list is ("macho" | "bundle", path), sorted deepest
    first; at equal depth standalone Mach-O files precede bundles.
    """
    bundles: list[Path] = []
    bundle_main_exes: set[Path] = set()
    machos: list[Path] = []

    for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
        current = Path(dirpath)
        # Skip symlinked directories (e.g. Sparkle.framework/Updater.app or Versions/Current).
        dirnames[:] = sorted(d for d in dirnames if not (current / d).is_symlink())
        for dname in dirnames:
            dpath = current / dname
            if _is_bundle_dir(dpath):
                bundles.append(dpath)
                main_exe = _bundle_main_executable(dpath)
                if main_exe is not None:
                    bundle_main_exes.add(main_exe)

        for fname in sorted(filenames):
            fpath = current / fname
            if is_macho_file(fpath):
                machos.append(fpath)

    items: list[tuple[str, Path]] = []
    for fpath in machos:
        if fpath.resolve() in bundle_main_exes:
            continue
        items.append(("macho", fpath))
    for bpath in bundles:
        items.append(("bundle", bpath))

    # Deepest path first; at equal depth sign standalone Mach-O files before bundles.
    items.sort(key=lambda item: (-len(item[1].parts), 0 if item[0] == "macho" else 1, str(item[1])))
    return items, discover_top_level_apps(root)


def discover_all_machos(root: Path) -> list[Path]:
    result: list[Path] = []
    for dirpath, dirnames, filenames in os.walk(root, followlinks=False):
        current = Path(dirpath)
        dirnames[:] = sorted(d for d in dirnames if not (current / d).is_symlink())
        for fname in sorted(filenames):
            fpath = current / fname
            if is_macho_file(fpath):
                result.append(fpath)
    return result


def _run(
    cmd: list[str],
    *,
    capture: bool = False,
    check: bool = True,
) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        cmd,
        check=check,
        text=True,
        capture_output=capture,
    )


def _export_existing_entitlements(target: Path) -> bytes | None:
    proc = subprocess.run(
        ["codesign", "-d", "--entitlements", "-", "--xml", str(target)],
        check=False,
        capture_output=True,
    )
    if proc.returncode != 0 or not proc.stdout:
        return None
    try:
        parsed = plistlib.loads(proc.stdout)
    except Exception:
        return None
    if not isinstance(parsed, dict) or not parsed:
        return None
    return proc.stdout


def _prepare_target_tree(paths: Iterable[Path], dry_run: bool) -> None:
    chmod_bin = shutil.which("chmod")
    xattr_bin = shutil.which("xattr")
    for path in paths:
        if not path.exists():
            continue
        if dry_run:
            if chmod_bin:
                print(f"[dry-run] {chmod_bin} -R u+w {path}")
            if xattr_bin:
                print(f"[dry-run] {xattr_bin} -cr {path}")
            continue
        if chmod_bin:
            _run([chmod_bin, "-R", "u+w", str(path)], check=False)
        if xattr_bin:
            _run([xattr_bin, "-cr", str(path)], check=False)


def _build_codesign_command(
    target: Path,
    identity: str,
    *,
    keychain: Path | None,
    hardened_runtime: bool,
    timestamp: bool,
    entitlements: Path | None,
    deep: bool = False,
    preserve_entitlements: bool = False,
) -> list[str]:
    cmd = ["codesign", "--force"]
    if deep:
        cmd.append("--deep")
    if preserve_entitlements:
        cmd.append("--preserve-metadata=entitlements")
    cmd.extend(["--sign", identity])
    if keychain is not None:
        cmd.extend(["--keychain", str(keychain)])
    if hardened_runtime:
        cmd.extend(["--options", "runtime"])
    if timestamp:
        cmd.append("--timestamp")
    elif identity != "-":
        # Developer ID identities contact Apple's TSA unless explicitly disabled.
        cmd.append("--timestamp=none")
    if entitlements is not None:
        cmd.extend(["--entitlements", str(entitlements)])
    cmd.append(str(target))
    return cmd


_TRANSIENT_CODESIGN_MARKERS = (
    "timestamp service is not available",
    "timestamp server",
    "timed out",
    "temporarily unavailable",
)


def _is_transient_codesign_error(detail: str) -> bool:
    lowered = detail.lower()
    return any(marker in lowered for marker in _TRANSIENT_CODESIGN_MARKERS)


def _run_codesign_with_retry(
    cmd: list[str],
    path: Path,
    retry_delays: tuple[int, ...] = (10, 20, 40, 60),
) -> None:
    attempt = 0
    while True:
        proc = _run(cmd, capture=True, check=False)
        if proc.returncode == 0:
            return
        detail = (proc.stderr or proc.stdout or "").strip()
        if attempt < len(retry_delays) and _is_transient_codesign_error(detail):
            delay = retry_delays[attempt]
            attempt += 1
            print(
                f"Transient codesign error for {path} (attempt {attempt}/{len(retry_delays) + 1}); "
                f"retrying in {delay}s:\n{detail}",
                flush=True,
            )
            time.sleep(delay)
            continue
        raise RuntimeError(f"codesign failed for {path} (rc={proc.returncode}):\n{detail}")


def cmd_sign(args: argparse.Namespace) -> int:
    root = Path(args.root).resolve()
    identity: str = args.identity
    is_adhoc = identity == "-"
    hardened_runtime = (not args.no_hardened_runtime) and (not is_adhoc)
    timestamp = (not args.no_timestamp) and (not is_adhoc)
    keychain = Path(args.keychain).resolve() if args.keychain else None

    entitlements: Path | None = None
    if args.entitlements:
        entitlements = Path(args.entitlements).resolve()
        if not entitlements.is_file():
            raise FileNotFoundError(f"Entitlements file not found: {entitlements}")
    else:
        entitlements = default_entitlements_path()

    items, top_level_apps = discover_signing_targets(root)
    _require_app_executables(top_level_apps)
    _require_code_only_macos_dir(top_level_apps)
    if not items:
        raise RuntimeError(f"No Mach-O binaries or macOS bundles found under {root}")

    prep_targets = list(top_level_apps)
    tools_dir = root / "Tools"
    if tools_dir.is_dir():
        prep_targets.append(tools_dir)
    _prepare_target_tree(prep_targets, dry_run=args.dry_run)

    print(
        f"Signing {len(items)} item(s) under {root} "
        f"(identity={'ad-hoc' if is_adhoc else identity}, "
        f"hardened_runtime={hardened_runtime}, timestamp={timestamp})"
    )

    with tempfile.TemporaryDirectory(prefix="lucia-entitlements-") as tmp_dir_str:
        tmp_dir = Path(tmp_dir_str)

        # Sign every Mach-O binary, nested bundle, and top-level .app bundle
        # inside-out without --deep. Contents/MacOS/ holds Mach-O binaries only,
        # so non-code files under Contents/Resources/ are sealed in CodeResources
        # with no macOS extended-attribute signatures.
        for index, (kind, path) in enumerate(items):
            target_entitlements: Path | None = None
            if kind == "bundle" and path.name in CORECLR_APP_BUNDLES:
                target_entitlements = entitlements
            elif kind == "macho" and path.name in CORECLR_STANDALONE_EXECUTABLES:
                target_entitlements = entitlements
            elif kind == "bundle" and not args.dry_run:
                preserved = _export_existing_entitlements(path)
                if preserved is not None:
                    ent_file = tmp_dir / f"entitlements-{index}.plist"
                    ent_file.write_bytes(preserved)
                    target_entitlements = ent_file

            cmd = _build_codesign_command(
                path,
                identity,
                keychain=keychain,
                hardened_runtime=hardened_runtime,
                timestamp=timestamp,
                entitlements=target_entitlements,
            )
            if args.dry_run:
                print(f"[dry-run] {' '.join(cmd)}")
                continue
            _run_codesign_with_retry(cmd, path)

    if args.dry_run:
        return 0

    for app in top_level_apps:
        proc = _run(["codesign", "--verify", "--deep", "--strict", "--verbose=2", str(app)], capture=True, check=False)
        if proc.returncode != 0:
            detail = (proc.stderr or proc.stdout or "").strip()
            raise RuntimeError(f"codesign verification failed for {app}:\n{detail}")

    if tools_dir.is_dir():
        for macho in discover_all_machos(tools_dir):
            proc = _run(["codesign", "--verify", "--strict", str(macho)], capture=True, check=False)
            if proc.returncode != 0:
                detail = (proc.stderr or proc.stdout or "").strip()
                raise RuntimeError(f"codesign verification failed for {macho}:\n{detail}")

    print(f"Signed and verified {len(items)} item(s) across {len(top_level_apps)} top-level app(s).")
    return 0


def _build_notary_auth_args(args: argparse.Namespace) -> list[str]:
    has_api_key = any((args.api_key_path, args.api_key_id, args.api_issuer))
    has_profile = bool(args.keychain_profile)
    has_apple_id = any((args.apple_id, args.team_id, args.password))

    modes = sum((has_api_key, has_profile, has_apple_id))
    if modes != 1:
        raise ValueError(
            "Specify exactly one notarization credential mode: "
            "(--api-key-path, --api-key-id, --api-issuer), --keychain-profile, "
            "or (--apple-id, --team-id, --password)."
        )

    if has_api_key:
        if not (args.api_key_path and args.api_key_id and args.api_issuer):
            raise ValueError("--api-key-path, --api-key-id, and --api-issuer are all required for API key mode.")
        key_path = Path(args.api_key_path).resolve()
        if not key_path.is_file():
            raise FileNotFoundError(f"App Store Connect API key file not found: {key_path}")
        return ["--key", str(key_path), "--key-id", args.api_key_id, "--issuer", args.api_issuer]

    if has_profile:
        return ["--keychain-profile", args.keychain_profile]

    if not (args.apple_id and args.team_id and args.password):
        raise ValueError("--apple-id, --team-id, and --password are all required for Apple ID mode.")
    return ["--apple-id", args.apple_id, "--team-id", args.team_id, "--password", args.password]


def cmd_notarize(args: argparse.Namespace) -> int:
    root = Path(args.root).resolve()
    top_level_apps = discover_top_level_apps(root)
    if not top_level_apps:
        raise RuntimeError(f"No top-level .app bundles found under {root}")
    _require_app_executables(top_level_apps)

    auth_args = _build_notary_auth_args(args)
    stage_sources = list(top_level_apps)
    tools_dir = root / "Tools"
    if tools_dir.is_dir():
        stage_sources.append(tools_dir)

    with tempfile.TemporaryDirectory(prefix="lucia-notary-") as tmp_dir_str:
        tmp_dir = Path(tmp_dir_str)
        stage_dir = tmp_dir / "payload"
        stage_dir.mkdir(parents=True, exist_ok=True)
        archive_path = tmp_dir / "lucia-notarize.zip"

        for src in stage_sources:
            _run(["ditto", str(src), str(stage_dir / src.name)])

        print(f"Archiving {len(stage_sources)} item(s) for notarization: {', '.join(p.name for p in stage_sources)}")
        _run(["ditto", "-c", "-k", "--keepParent", str(stage_dir), str(archive_path)])

        submit_cmd = [
            "xcrun",
            "notarytool",
            "submit",
            str(archive_path),
            *auth_args,
            "--wait",
            "--output-format",
            "json",
        ]
        if args.timeout:
            submit_cmd.extend(["--timeout", args.timeout])

        print("Submitting archive to Apple Notary Service...")
        submit_proc = _run(submit_cmd, capture=True, check=False)
        raw_output = (submit_proc.stdout or "").strip()
        submission_id = ""
        status = ""
        try:
            payload = json.loads(raw_output) if raw_output else {}
            submission_id = str(payload.get("id", ""))
            status = str(payload.get("status", ""))
        except json.JSONDecodeError:
            payload = {}

        if submit_proc.returncode != 0 or status != "Accepted":
            log_text = ""
            if submission_id:
                log_proc = _run(
                    ["xcrun", "notarytool", "log", submission_id, *auth_args],
                    capture=True,
                    check=False,
                )
                log_text = (log_proc.stdout or log_proc.stderr or "").strip()
            stderr_text = (submit_proc.stderr or "").strip()
            message = [
                f"Notarization failed (rc={submit_proc.returncode}, status={status or 'unknown'}, id={submission_id or 'unknown'})."
            ]
            if stderr_text:
                message.append(f"notarytool stderr:\n{stderr_text}")
            if raw_output and not payload:
                message.append(f"notarytool stdout:\n{raw_output}")
            if log_text:
                message.append(f"notarytool log ({submission_id}):\n{log_text}")
            raise RuntimeError("\n\n".join(message))

        print(f"Notarization accepted (submission id: {submission_id}).")

    if not args.skip_staple:
        for app in top_level_apps:
            print(f"Stapling notarization ticket to {app.name}...")
            _run(["xcrun", "stapler", "staple", str(app)])
            _run(["xcrun", "stapler", "validate", str(app)])

    return 0


def _inspect_signature_details(target: Path) -> str:
    proc = _run(["codesign", "-dvv", str(target)], capture=True, check=False)
    if proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip()
        raise RuntimeError(f"codesign -dvv failed for {target}:\n{detail}")
    return (proc.stderr or "") + "\n" + (proc.stdout or "")


def _is_dynamic_library(path: Path) -> bool:
    return path.suffix in {".dylib", ".so"}


def cmd_verify(args: argparse.Namespace) -> int:
    root = Path(args.root).resolve()
    top_level_apps = discover_top_level_apps(root)
    if not top_level_apps:
        raise RuntimeError(f"No top-level .app bundles found under {root}")
    _require_app_executables(top_level_apps)
    _require_code_only_macos_dir(top_level_apps)

    for app in top_level_apps:
        proc = _run(["codesign", "--verify", "--deep", "--strict", str(app)], capture=True, check=False)
        if proc.returncode != 0:
            detail = (proc.stderr or proc.stdout or "").strip()
            raise RuntimeError(f"Strict deep signature verification failed for {app}:\n{detail}")

    machos = discover_all_machos(root)
    for macho in machos:
        proc = _run(["codesign", "--verify", "--strict", str(macho)], capture=True, check=False)
        if proc.returncode != 0:
            detail = (proc.stderr or proc.stdout or "").strip()
            raise RuntimeError(f"Strict signature verification failed for {macho}:\n{detail}")

    if args.require_developer_id:
        for target in [*top_level_apps, *machos]:
            info = _inspect_signature_details(target)
            if "Authority=Developer ID Application:" not in info:
                raise RuntimeError(f"{target} is not signed with a Developer ID Application certificate.")
            if "Timestamp=" not in info:
                raise RuntimeError(f"{target} is missing a secure timestamp.")
            if (target in top_level_apps or not _is_dynamic_library(target)) and "(runtime)" not in info:
                raise RuntimeError(f"{target} does not have Hardened Runtime enabled.")

    if args.require_notarized:
        for app in top_level_apps:
            stapler_proc = _run(["xcrun", "stapler", "validate", str(app)], capture=True, check=False)
            if stapler_proc.returncode != 0:
                detail = (stapler_proc.stderr or stapler_proc.stdout or "").strip()
                raise RuntimeError(f"Stapler validation failed for {app}:\n{detail}")
            spctl_proc = _run(["spctl", "--assess", "--type", "exec", "-vv", str(app)], capture=True, check=False)
            if spctl_proc.returncode != 0:
                detail = (spctl_proc.stderr or spctl_proc.stdout or "").strip()
                raise RuntimeError(f"Gatekeeper assessment failed for {app}:\n{detail}")

    print(
        f"Verified {len(top_level_apps)} top-level app(s) and {len(machos)} Mach-O file(s) under {root}."
    )
    return 0


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Sign, notarize, and verify macOS Lucia Engine release artifacts.")
    subparsers = parser.add_subparsers(dest="command", required=True)

    sign_parser = subparsers.add_parser("sign", help="Sign Mach-O binaries and bundles inside-out.")
    sign_parser.add_argument("--root", required=True, help="Directory containing staged .app bundles (and optional Tools/).")
    sign_parser.add_argument("--identity", required=True, help="Signing identity name or SHA-1 hash ('-' for ad-hoc).")
    sign_parser.add_argument("--entitlements", default="", help="CoreCLR entitlements plist path.")
    sign_parser.add_argument("--keychain", default="", help="Optional keychain path containing the signing identity.")
    sign_parser.add_argument("--no-hardened-runtime", action="store_true", help="Disable --options runtime.")
    sign_parser.add_argument("--no-timestamp", action="store_true", help="Disable --timestamp.")
    sign_parser.add_argument("--dry-run", action="store_true", help="Print commands without modifying files.")
    sign_parser.set_defaults(func=cmd_sign)

    notarize_parser = subparsers.add_parser("notarize", help="Submit release bundles to Apple Notary Service and staple.")
    notarize_parser.add_argument("--root", required=True, help="Directory containing signed .app bundles (and optional Tools/).")
    notarize_parser.add_argument("--api-key-path", default="", help="Path to App Store Connect API key (.p8).")
    notarize_parser.add_argument("--api-key-id", default="", help="App Store Connect API key ID.")
    notarize_parser.add_argument("--api-issuer", default="", help="App Store Connect API issuer UUID.")
    notarize_parser.add_argument("--keychain-profile", default="", help="Saved xcrun notarytool keychain profile name.")
    notarize_parser.add_argument("--apple-id", default="", help="Apple Account email for notarization.")
    notarize_parser.add_argument("--team-id", default="", help="Apple Developer Team ID.")
    notarize_parser.add_argument("--password", default="", help="App-specific password for notarization.")
    notarize_parser.add_argument("--timeout", default="30m", help="Wait timeout passed to notarytool (default: 30m).")
    notarize_parser.add_argument("--skip-staple", action="store_true", help="Do not staple accepted tickets.")
    notarize_parser.set_defaults(func=cmd_notarize)

    verify_parser = subparsers.add_parser("verify", help="Verify macOS signatures and optional notarization.")
    verify_parser.add_argument("--root", required=True, help="Directory containing .app bundles to verify.")
    verify_parser.add_argument(
        "--require-developer-id",
        action="store_true",
        help="Require Developer ID Application authority, secure timestamp, and Hardened Runtime.",
    )
    verify_parser.add_argument(
        "--require-notarized",
        action="store_true",
        help="Require valid stapled ticket and Gatekeeper acceptance.",
    )
    verify_parser.set_defaults(func=cmd_verify)

    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        return int(args.func(args))
    except Exception as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
