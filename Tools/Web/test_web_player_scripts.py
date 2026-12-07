#!/usr/bin/env python3
"""Export the smoke project with a C# system and verify its third update in a browser."""

import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--template", required=True, type=Path)
    parser.add_argument("--shaderpkg-dir", required=True, type=Path)
    parser.add_argument("--material-cook", required=True, type=Path)
    parser.add_argument("--out", type=Path, help="retain the exported smoke game here")
    parser.add_argument("--port", type=int, default=8123)
    parser.add_argument("--cdp-port", type=int, default=9222)
    args = parser.parse_args()
    tools = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(prefix="lucia-web-script-smoke-") as directory:
        root = Path(directory)
        project = root / "game"
        shutil.copytree(tools / "smoke-project", project)
        assets = project / "Assets"
        files = [{"source": str(path), "path": path.relative_to(project).as_posix()}
                 for path in sorted(assets.rglob("*")) if path.is_file()]
        content = root / "content.json"
        content.write_text(json.dumps({"files": files}))
        shutil.copytree(tools.parents[1] / "Tests/Wasm/WebPlayerScripts", assets / "Scripts")
        dist = args.out or root / "dist"
        subprocess.run([sys.executable, tools / "export_web_player.py", "--project", project,
                        "--out", dist, "--content-list", content, "--template", args.template,
                        "--shaderpkg-dir", args.shaderpkg_dir, "--material-cook", args.material_cook],
                       check=True)
        subprocess.run([sys.executable, tools / "browser_gate.py", "--root", dist,
                        "--port", str(args.port), "--cdp-port", str(args.cdp_port),
                        "--chrome-flag=--mute-audio",
                        "--expect", "TerrainGrass: placement compute pipeline ready",
                        "--expect", "CBTRenderFeature: initialized (kernels",
                        "--expect", "First GameSystemRunner tick completed (mode=Mono WebAssembly AOT)",
                        "--expect", "WebPlayer C# tick 3 created entity"], check=True)


if __name__ == "__main__":
    main()
