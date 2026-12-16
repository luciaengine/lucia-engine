#!/usr/bin/env python3
"""Extract a minimal private .NET 10 runtime tree for bundling with Lucia Engine."""

from __future__ import annotations

import argparse
import os
import platform
import shutil
import subprocess
import sys
from pathlib import Path

PLATFORM_BINARIES: dict[str, tuple[str, str]] = {
    "win-x64": ("hostfxr.dll", "coreclr.dll"),
    "linux-x64": ("libhostfxr.so", "libcoreclr.so"),
    "osx-arm64": ("libhostfxr.dylib", "libcoreclr.dylib"),
    "osx-x64": ("libhostfxr.dylib", "libcoreclr.dylib"),
}


def detect_platform() -> str:
    """Return the Steam/RID platform key for the current host."""
    sys_name = platform.system().lower()
    machine = platform.machine().lower()
    if sys_name == "windows":
        return "win-x64"
    if sys_name == "linux":
        return "linux-x64"
    if sys_name == "darwin":
        return "osx-arm64" if machine in ("arm64", "aarch64") else "osx-x64"
    raise RuntimeError(f"Unsupported host platform: {sys_name} ({machine})")


def discover_dotnet_root() -> Path:
    """Locate the active .NET 10 SDK/runtime root directory."""
    env_root = os.environ.get("DOTNET_ROOT", "").strip()
    if env_root:
        candidate = Path(env_root)
        if (candidate / "host" / "fxr").is_dir():
            return candidate

    dotnet_exe = shutil.which("dotnet")
    if dotnet_exe:
        exe_path = Path(dotnet_exe).resolve()
        if (exe_path.parent / "host" / "fxr").is_dir():
            return exe_path.parent
        try:
            out = subprocess.check_output(
                [dotnet_exe, "--list-runtimes"],
                text=True,
                stderr=subprocess.DEVNULL,
            )
            for line in out.splitlines():
                if line.startswith("Microsoft.NETCore.App 10.") and "[" in line:
                    shared_dir = Path(line.split("[", 1)[1].rstrip("]"))
                    root = shared_dir.parent.parent
                    if (root / "host" / "fxr").is_dir():
                        return root
        except (OSError, subprocess.CalledProcessError):
            pass

    home_dotnet = Path.home() / ".dotnet"
    if (home_dotnet / "host" / "fxr").is_dir():
        return home_dotnet

    raise FileNotFoundError(
        "Could not locate a .NET 10 root directory. Pass --source-dotnet-root explicitly."
    )


def _find_latest_major_10_dir(parent: Path, kind: str) -> Path:
    if not parent.is_dir():
        raise FileNotFoundError(f"Missing {kind} directory: {parent}")
    candidates = sorted(
        (p for p in parent.iterdir() if p.is_dir() and p.name.startswith("10.")),
        key=lambda p: [int(x) if x.isdigit() else x for x in p.name.replace("-", ".").split(".")],
    )
    if not candidates:
        raise FileNotFoundError(f"No .NET 10.x directory found under {parent}")
    return candidates[-1]


def prepare_dotnet_runtime(source_root: Path, output_dir: Path, target_platform: str) -> dict[str, str]:
    """Copy the minimal .NET 10 hostfxr + Microsoft.NETCore.App runtime tree to output_dir."""
    if target_platform not in PLATFORM_BINARIES:
        raise ValueError(
            f"Unsupported platform '{target_platform}'. Expected one of: {', '.join(PLATFORM_BINARIES)}"
        )

    source_root = source_root.resolve()
    fxr_src = _find_latest_major_10_dir(source_root / "host" / "fxr", "host/fxr")
    runtime_src = _find_latest_major_10_dir(
        source_root / "shared" / "Microsoft.NETCore.App",
        "shared/Microsoft.NETCore.App",
    )

    hostfxr_name, coreclr_name = PLATFORM_BINARIES[target_platform]
    if not (fxr_src / hostfxr_name).is_file():
        raise FileNotFoundError(
            f"Missing {hostfxr_name} in {fxr_src} for target platform '{target_platform}'"
        )
    if not (runtime_src / coreclr_name).is_file():
        raise FileNotFoundError(
            f"Missing {coreclr_name} in {runtime_src} for target platform '{target_platform}'"
        )

    if output_dir.exists():
        shutil.rmtree(output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)

    fxr_dst = output_dir / "host" / "fxr" / fxr_src.name
    runtime_dst = output_dir / "shared" / "Microsoft.NETCore.App" / runtime_src.name
    fxr_dst.parent.mkdir(parents=True, exist_ok=True)
    runtime_dst.parent.mkdir(parents=True, exist_ok=True)

    shutil.copytree(fxr_src, fxr_dst, symlinks=True)
    shutil.copytree(runtime_src, runtime_dst, symlinks=True)

    for notice in ("LICENSE.txt", "ThirdPartyNotices.txt"):
        notice_path = source_root / notice
        if notice_path.is_file():
            shutil.copy2(notice_path, output_dir / notice)

    return {
        "platform": target_platform,
        "source_root": str(source_root),
        "output_dir": str(output_dir),
        "hostfxr_version": fxr_src.name,
        "runtime_version": runtime_src.name,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--source-dotnet-root",
        type=Path,
        default=None,
        help="Path to the .NET 10 SDK/runtime root (auto-detected if omitted)",
    )
    parser.add_argument(
        "--output",
        type=Path,
        required=True,
        help="Destination directory for the minimal .NET 10 runtime tree",
    )
    parser.add_argument(
        "--platform",
        default=None,
        choices=sorted(PLATFORM_BINARIES),
        help="Target platform RID (auto-detected from host if omitted)",
    )
    args = parser.parse_args(argv)

    target_platform = args.platform or detect_platform()
    source_root = args.source_dotnet_root or discover_dotnet_root()
    info = prepare_dotnet_runtime(source_root, args.output, target_platform)
    print(
        f"Prepared private .NET {info['runtime_version']} runtime ({info['platform']}) at {info['output_dir']}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
