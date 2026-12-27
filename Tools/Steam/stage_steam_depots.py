#!/usr/bin/env python3
"""Stage, validate, and generate SteamPipe VDF build scripts for Lucia Engine depots."""

from __future__ import annotations

import argparse
import fnmatch
import json
import os
import shutil
import sys
import tarfile
import tempfile
import zipfile
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class PlatformSpec:
    """Layout and validation rules for one SteamPipe platform depot."""

    key: str
    default_depot_id: int
    hostfxr_file: str
    coreclr_file: str
    is_macos: bool = False


PLATFORMS: dict[str, PlatformSpec] = {
    "windows-x64": PlatformSpec(
        key="windows-x64",
        default_depot_id=1,
        hostfxr_file="hostfxr.dll",
        coreclr_file="coreclr.dll",
    ),
    "macos-arm64": PlatformSpec(
        key="macos-arm64",
        default_depot_id=2,
        hostfxr_file="libhostfxr.dylib",
        coreclr_file="libcoreclr.dylib",
        is_macos=True,
    ),
    "macos-x64": PlatformSpec(
        key="macos-x64",
        default_depot_id=3,
        hostfxr_file="libhostfxr.dylib",
        coreclr_file="libcoreclr.dylib",
        is_macos=True,
    ),
    "linux-x64": PlatformSpec(
        key="linux-x64",
        default_depot_id=4,
        hostfxr_file="libhostfxr.so",
        coreclr_file="libcoreclr.so",
    ),
}

EXCLUDED_DIR_NAMES = {".git", "__pycache__", "Tests"}
EXCLUDED_FILE_PATTERNS = ("*.profraw", ".DS_Store", "Thumbs.db")


def _extract_archive(archive_path: Path, dest_dir: Path) -> Path:
    if archive_path.suffix.lower() == ".zip":
        with zipfile.ZipFile(archive_path, "r") as zf:
            zf.extractall(dest_dir)
    elif archive_path.name.endswith((".tar.gz", ".tgz")):
        with tarfile.open(archive_path, "r:gz") as tf:
            tf.extractall(dest_dir)
    else:
        raise ValueError(f"Unsupported archive format: {archive_path}")

    entries = [p for p in dest_dir.iterdir() if p.name != "__MACOSX"]
    if len(entries) == 1 and entries[0].is_dir():
        return entries[0]
    return dest_dir


def _resolve_input_root(source: Path, temp_root: Path) -> Path:
    if source.is_dir():
        return source
    if source.is_file():
        extract_dir = temp_root / f"extract-{source.stem}"
        extract_dir.mkdir(parents=True, exist_ok=True)
        return _extract_archive(source, extract_dir)
    raise FileNotFoundError(f"Input path does not exist: {source}")


def _copy_filtered_tree(src: Path, dst: Path, keep_pdb: bool, *, windows: bool = False) -> None:
    patterns = list(EXCLUDED_FILE_PATTERNS)
    if not keep_pdb:
        patterns.append("*.pdb")

    def _ignore(directory: str, names: list[str]) -> set[str]:
        ignored: set[str] = set()
        for name in names:
            full = Path(directory) / name
            if windows and name == "EnginePackageAuthoringRoot.txt" and full.parent.name == "Packages":
                ignored.add(name)
            elif windows and name.startswith(".") and (full.is_dir() or name not in (".assetignore", ".assetmanifest")):
                ignored.add(name)
            elif full.is_dir() and name in EXCLUDED_DIR_NAMES:
                ignored.add(name)
            elif any(fnmatch.fnmatch(name, pat) for pat in patterns):
                ignored.add(name)
        return ignored

    shutil.copytree(src, dst, symlinks=True, ignore=_ignore, dirs_exist_ok=True)


def _normalize_macos_layout(source_root: Path, depot_dir: Path, keep_pdb: bool) -> None:
    """Copy macOS package or raw build directory into standard Editor.app + Player.app depot root."""
    if (source_root / "Editor.app").is_dir():
        _copy_filtered_tree(source_root, depot_dir, keep_pdb=keep_pdb)
        return

    if (source_root / "Apps" / "Editor" / "Editor.app").is_dir():
        depot_dir.mkdir(parents=True, exist_ok=True)
        _copy_filtered_tree(source_root / "Apps" / "Editor" / "Editor.app", depot_dir / "Editor.app", keep_pdb)
        player_app = source_root / "Apps" / "Player" / "Player.app"
        if player_app.is_dir():
            _copy_filtered_tree(player_app, depot_dir / "Player.app", keep_pdb)
        for extra in ("Tools", "LICENSE", "THIRD_PARTY_NOTICES.md", "README.txt"):
            extra_path = source_root / extra
            if extra_path.is_dir():
                _copy_filtered_tree(extra_path, depot_dir / extra, keep_pdb)
            elif extra_path.is_file():
                shutil.copy2(extra_path, depot_dir / extra)
        return

    raise FileNotFoundError(
        f"Could not find Editor.app at '{source_root / 'Editor.app'}' or '{source_root / 'Apps/Editor/Editor.app'}'"
    )


def _require_windows_x64(path: Path) -> None:
    if not path.is_file():
        raise FileNotFoundError(f"Missing Windows binary: {path}")
    with path.open("rb") as binary:
        dos = binary.read(64)
        binary.seek(int.from_bytes(dos[60:64], "little"))
        # PE signature followed by IMAGE_FILE_MACHINE_AMD64.
        if not dos.startswith(b"MZ") or binary.read(6) != b"PE\0\0\x64\x86":
            raise ValueError(f"Expected a Windows x64 binary: {path}")


def _validate_bundled_dotnet(dotnet_root: Path, spec: PlatformSpec) -> None:
    if not dotnet_root.is_dir():
        raise FileNotFoundError(f"Bundled .NET 10 directory missing: {dotnet_root}")
    fxr_matches = list((dotnet_root / "host" / "fxr").glob(f"10.*/{spec.hostfxr_file}"))
    coreclr_matches = list(
        (dotnet_root / "shared" / "Microsoft.NETCore.App").glob(f"10.*/{spec.coreclr_file}")
    )
    if not fxr_matches:
        raise FileNotFoundError(
            f"Bundled .NET 10 hostfxr ({spec.hostfxr_file}) missing under {dotnet_root / 'host' / 'fxr'}"
        )
    if not coreclr_matches:
        raise FileNotFoundError(
            f"Bundled .NET 10 runtime ({spec.coreclr_file}) missing under {dotnet_root / 'shared' / 'Microsoft.NETCore.App'}"
        )
    if spec.key == "windows-x64":
        for library in fxr_matches + coreclr_matches:
            _require_windows_x64(library)


def _validate_player_sources(template: Path) -> None:
    manifest = template / "DesktopSources.txt"
    sources = [line.strip() for line in manifest.read_text(encoding="utf-8").splitlines()
               if line.strip() and not line.lstrip().startswith("#")]
    if not sources:
        raise ValueError(f"No desktop player sources in {manifest}")
    for source in sources:
        relative = Path(source)
        if (relative.is_absolute() or any(char in source for char in "\\:;")
                or any(part in (".", "..") for part in source.split("/"))
                or relative.suffix not in (".cpp", ".h")):
            raise ValueError(f"Invalid desktop player source: {source}")
        if not (template / relative).is_file():
            raise FileNotFoundError(f"Missing desktop player source: {template / relative}")


def validate_depot(depot_dir: Path, spec: PlatformSpec, require_bundled_dotnet: bool) -> None:
    """Verify staged depot binaries, assets, legal files, updater lockout, and optional .NET runtime."""
    for legal_file in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        if not (depot_dir / legal_file).is_file():
            raise FileNotFoundError(f"[{spec.key}] Missing legal notice file: {depot_dir / legal_file}")

    if spec.is_macos:
        editor_bin = depot_dir / "Editor.app" / "Contents" / "MacOS" / "Editor"
        player_bin = depot_dir / "Player.app" / "Contents" / "MacOS" / "Player"
        if not editor_bin.is_file():
            raise FileNotFoundError(f"[{spec.key}] Missing Editor binary: {editor_bin}")
        if not player_bin.is_file():
            raise FileNotFoundError(f"[{spec.key}] Missing Player binary: {player_bin}")

        editor_shaders = depot_dir / "Editor.app" / "Contents" / "Resources" / "Assets" / "Shaders"
        player_shaders = depot_dir / "Player.app" / "Contents" / "Resources" / "Assets" / "Shaders"
        if not editor_shaders.is_dir():
            raise FileNotFoundError(f"[{spec.key}] Missing Editor shaders: {editor_shaders}")
        if not player_shaders.is_dir():
            raise FileNotFoundError(f"[{spec.key}] Missing Player shaders: {player_shaders}")

        for app_name in ("Editor.app", "Player.app"):
            app_dir = depot_dir / app_name
            sparkle_fw = app_dir / "Contents" / "Frameworks" / "Sparkle.framework"
            if sparkle_fw.exists():
                raise RuntimeError(
                    f"[{spec.key}] Steam builds must not bundle external updater: {sparkle_fw}"
                )
            info_plist = app_dir / "Contents" / "Info.plist"
            if info_plist.is_file():
                plist_text = info_plist.read_text(encoding="utf-8", errors="ignore")
                if "SUFeedURL" in plist_text or "SUPublicEDKey" in plist_text:
                    raise RuntimeError(
                        f"[{spec.key}] {info_plist} contains Sparkle keys (SUFeedURL/SUPublicEDKey); "
                        "configure with -DGE_STEAM_DISTRIBUTION=ON -DGE_ENABLE_EDITOR_UPDATES=OFF."
                    )

        if require_bundled_dotnet:
            _validate_bundled_dotnet(depot_dir / "Editor.app" / "Contents" / "Resources" / "Dotnet", spec)
        return

    if spec.key == "windows-x64":
        required_bins = [
            depot_dir / "Apps" / "Editor" / "Editor.exe",
            depot_dir / "Apps" / "Player" / "Player.exe",
        ]
    else:
        required_bins = [
            depot_dir / "Apps" / "Editor" / "Editor",
            depot_dir / "Apps" / "Editor" / "Editor.bin",
            depot_dir / "Apps" / "Player" / "Player",
        ]

    for bin_path in required_bins:
        if not bin_path.is_file():
            raise FileNotFoundError(f"[{spec.key}] Missing executable: {bin_path}")

    if spec.key == "windows-x64":
        for executable in required_bins:
            _require_windows_x64(executable)
            for library in ("Engine.dll", "GameEngine.Native.dll"):
                _require_windows_x64(executable.parent / library)
        editor = depot_dir / "Apps" / "Editor"
        _require_windows_x64(editor / "EditorSDK.dll")
        _require_windows_x64(editor / "nethost.dll")
        _validate_player_sources(editor / "SDK/templates/Player")
        for tool in ("MaterialVariantCook.exe", "Engine.dll"):
            _require_windows_x64(depot_dir / "Tools" / tool)
        for relative in ("SDK/nativescripting/manifest.txt", "SDK/lib/Release/Engine.lib",
                         "SDK/cmake/GameEngineConfig.cmake", "SDK/templates/Player/GeneratedCMakeLists.txt.in",
                         "ProjectTemplates/Blank/Assets/Scenes/Main.scene"):
            if not (editor / relative).is_file():
                raise FileNotFoundError(f"Missing Windows export input: {editor / relative}")

    for app in ("Editor", "Player"):
        shaders_dir = depot_dir / "Apps" / app / "Assets" / "Shaders"
        if not shaders_dir.is_dir():
            raise FileNotFoundError(f"[{spec.key}] Missing {app} shaders: {shaders_dir}")

    if require_bundled_dotnet:
        _validate_bundled_dotnet(depot_dir / "Apps" / "Editor" / "Dotnet", spec)


def _vdf_escape(value: str) -> str:
    return value.replace("\\", "\\\\").replace('"', '\\"')


def _write_depot_vdf(scripts_dir: Path, spec: PlatformSpec, depot_id: int, content_dir: Path) -> Path:
    vdf_path = scripts_dir / f"depot_{spec.key}.vdf"
    rel_content = f"../content/{spec.key}"
    lines = [
        '"DepotBuildConfig"',
        "{",
        f'  "DepotID" "{depot_id}"',
        f'  "ContentRoot" "{_vdf_escape(rel_content)}"',
        '  "FileMapping"',
        "  {",
        '    "LocalPath" "*"',
        '    "DepotPath" "."',
        '    "recursive" "1"',
        "  }",
        '  "FileExclusion" "*.pdb"',
        '  "FileExclusion" "*.profraw"',
        '  "FileExclusion" ".DS_Store"',
    ]
    executable_paths: set[str] = set()
    if spec.key == "linux-x64":
        executable_paths.update(
            {
                "Apps/Editor/Editor",
                "Apps/Editor/Editor.bin",
                "Apps/Player/Player",
            }
        )
    elif spec.key.startswith("macos-"):
        executable_paths.update(
            {
                "Editor.app/Contents/MacOS/Editor",
                "Player.app/Contents/MacOS/Player",
            }
        )
    if spec.key == "linux-x64" or spec.key.startswith("macos-"):
        for root, _, files in os.walk(content_dir):
            root_path = Path(root)
            for fname in files:
                fpath = root_path / fname
                if fpath.is_symlink() or not fpath.is_file():
                    continue
                rel = fpath.relative_to(content_dir).as_posix()
                mode = fpath.stat().st_mode
                parts = rel.split("/")
                is_bundle_bin = (
                    spec.key.startswith("macos-")
                    and len(parts) >= 4
                    and parts[-3] == "Contents"
                    and parts[-2] == "MacOS"
                    and not fname.endswith((".dylib", ".so", ".json", ".txt", ".xml", ".css", ".png", ".svg", ".plist"))
                )
                if (mode & 0o111) != 0 or is_bundle_bin:
                    executable_paths.add(rel)
    for rel_path in sorted(executable_paths):
        lines.extend(
            [
                '  "FileProperties"',
                "  {",
                f'    "LocalPath" "{_vdf_escape(rel_path)}"',
                '    "Attributes" "executable"',
                "  }",
            ]
        )
    lines.append("}")
    vdf_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return vdf_path


def _write_app_vdf(
    scripts_dir: Path,
    app_id: int,
    desc: str,
    set_live: str,
    depot_entries: list[tuple[int, str]],
) -> Path:
    vdf_path = scripts_dir / "app_build.vdf"
    lines = [
        '"appbuild"',
        "{",
        f'  "appid" "{app_id}"',
        f'  "desc" "{_vdf_escape(desc)}"',
        '  "buildoutput" "../output/"',
        '  "contentroot" "../content/"',
        f'  "setlive" "{_vdf_escape(set_live)}"',
        '  "preview" "0"',
        '  "local" ""',
        '  "depots"',
        "  {",
    ]
    for depot_id, depot_vdf_name in depot_entries:
        lines.append(f'    "{depot_id}" "{_vdf_escape(depot_vdf_name)}"')
    lines.extend(["  }", "}"])
    vdf_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return vdf_path


def _tree_stats(root: Path) -> tuple[int, int]:
    file_count = 0
    total_bytes = 0
    for path in root.rglob("*"):
        if path.is_file() and not path.is_symlink():
            file_count += 1
            total_bytes += path.stat().st_size
    return file_count, total_bytes


def stage_depots(
    output_dir: Path,
    inputs: dict[str, Path],
    depot_ids: dict[str, int],
    app_id: int,
    desc: str,
    set_live: str,
    require_bundled_dotnet: bool,
    keep_pdb: bool,
) -> dict[str, object]:
    """Stage selected platform builds into SteamPipe directory structure and generate VDFs."""
    if not inputs:
        raise ValueError("At least one platform input (--windows-x64, --macos-arm64, --macos-x64, --linux-x64) is required.")

    content_root = output_dir / "content"
    scripts_dir = output_dir / "scripts"
    build_output_dir = output_dir / "output"
    content_root.mkdir(parents=True, exist_ok=True)
    scripts_dir.mkdir(parents=True, exist_ok=True)
    build_output_dir.mkdir(parents=True, exist_ok=True)

    staged_summary: dict[str, dict[str, object]] = {}
    depot_vdf_entries: list[tuple[int, str]] = []

    with tempfile.TemporaryDirectory(prefix="lucia-steam-stage-") as tmp:
        tmp_path = Path(tmp)
        for key, raw_input in inputs.items():
            spec = PLATFORMS[key]
            depot_id = depot_ids.get(key, spec.default_depot_id)
            resolved_src = _resolve_input_root(raw_input, tmp_path)
            depot_dir = content_root / key
            if depot_dir.exists():
                shutil.rmtree(depot_dir)

            if spec.is_macos:
                _normalize_macos_layout(resolved_src, depot_dir, keep_pdb=keep_pdb)
            else:
                _copy_filtered_tree(resolved_src, depot_dir, keep_pdb=keep_pdb, windows=key == "windows-x64")

            validate_depot(depot_dir, spec, require_bundled_dotnet=require_bundled_dotnet)
            if key == "windows-x64":
                # Discover tools on the customer's machine instead of using runner paths.
                sdk_manifest = depot_dir / "Apps/Editor/SDK/nativescripting/manifest.txt"
                if not sdk_manifest.resolve().is_relative_to(depot_dir.resolve()):
                    raise ValueError("SDK manifest points outside the depot")
                lines = sdk_manifest.read_text(encoding="utf-8").splitlines(keepends=True)
                portable = "".join(line for line in lines if not line.startswith(("cmake=", "dotnet=")))
                sdk_manifest.write_text(portable, encoding="utf-8")
            depot_vdf = _write_depot_vdf(scripts_dir, spec, depot_id, depot_dir)
            depot_vdf_entries.append((depot_id, depot_vdf.name))
            files, size_bytes = _tree_stats(depot_dir)
            staged_summary[key] = {
                "depot_id": depot_id,
                "content_dir": str(depot_dir),
                "vdf": str(depot_vdf),
                "file_count": files,
                "total_bytes": size_bytes,
            }

    app_vdf = _write_app_vdf(scripts_dir, app_id, desc, set_live, depot_vdf_entries)
    manifest = {
        "app_id": app_id,
        "description": desc,
        "set_live": set_live,
        "require_bundled_dotnet": require_bundled_dotnet,
        "app_vdf": str(app_vdf),
        "depots": staged_summary,
    }
    manifest_path = output_dir / "steam-manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="SteamPipe staging output directory")
    parser.add_argument("--app-id", type=int, default=0, help="Steamworks App ID (default: 0 dry-run placeholder)")
    parser.add_argument("--desc", default="Lucia Engine SteamPipe build", help="Steam build description")
    parser.add_argument("--set-live", default="", help="Optional Steam branch to set live (e.g. staging, beta)")
    parser.add_argument("--require-bundled-dotnet", action="store_true", help="Fail if private .NET 10 runtime is missing")
    parser.add_argument("--keep-pdb", action="store_true", help="Keep Windows PDB files in staged content")

    for key, spec in PLATFORMS.items():
        parser.add_argument(f"--{key}", type=Path, default=None, help=f"Path to {key} package dir or archive")
        parser.add_argument(
            f"--depot-{key}",
            type=int,
            default=spec.default_depot_id,
            help=f"Steam Depot ID for {key} (default: {spec.default_depot_id})",
        )

    args = parser.parse_args(argv)
    inputs: dict[str, Path] = {}
    depot_ids: dict[str, int] = {}
    for key in PLATFORMS:
        attr = key.replace("-", "_")
        val = getattr(args, attr)
        if val is not None:
            inputs[key] = val
            depot_ids[key] = getattr(args, f"depot_{attr}")

    manifest = stage_depots(
        output_dir=args.output,
        inputs=inputs,
        depot_ids=depot_ids,
        app_id=args.app_id,
        desc=args.desc,
        set_live=args.set_live,
        require_bundled_dotnet=args.require_bundled_dotnet,
        keep_pdb=args.keep_pdb,
    )
    print(f"Staged {len(manifest['depots'])} Steam depot(s); app_build.vdf: {manifest['app_vdf']}")
    for key, info in manifest["depots"].items():
        mb = info["total_bytes"] / (1024 * 1024)
        print(f"  - {key} (depot {info['depot_id']}): {info['file_count']} files, {mb:.1f} MiB")
    return 0


if __name__ == "__main__":
    sys.exit(main())
