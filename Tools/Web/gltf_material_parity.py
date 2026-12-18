#!/usr/bin/env python3
"""Stage or measure the imported glTF UV parity fixture.

    python Tools/Web/gltf_material_parity.py stage /tmp/gltf-parity
    python Tools/Web/gltf_material_parity.py check browser.png [native-path-tracer.png ...]

Export the staged project's Assets/Scenes/Web.scene with its Web render graph.
Capture the exported Player using the browser gate:

    python Tools/Web/browser_gate.py --root /tmp/gltf-export --viewport 960 540 \
        --chrome-flag=--mute-audio --chrome-flag=--enable-unsafe-webgpu \
        --expect "WEBPLAYER: initialized" --seconds 30 --screenshot browser.png

For native captures, use Assets/Scenes/Native.scene and the stock native forward
render graph. The scene uses the same fixed camera and enables the global path
tracer. Confirm the materials and renderer are active before sampling.
"""

from __future__ import annotations

import argparse
import json
import math
import shutil
from pathlib import Path

from browser_gate import PngRows

REPO = Path(__file__).resolve().parents[2]
FIXTURE = REPO / "Tests/Assets/GltfMaterialParityProject"
GRAPH = Path("Assets/RenderPipelines/Web.rendergraph")
FRAME_SIZE = (960, 540)
PATCH_RADIUS = 8
CAMERA_DISTANCE = 4.5
VERTICAL_FOV = 44
PATCHES = {"left outer": -1.22, "left inner": -0.58, "right inner": 0.58, "right outer": 1.22}


def Stage(project: Path) -> None:
    shutil.copytree(FIXTURE, project)
    graph = project / GRAPH
    graph.parent.mkdir()
    shutil.copy2(Path(__file__).parent / "smoke-project" / GRAPH, graph)


def Measure(image: Path) -> dict[str, list[float]]:
    width, height = FRAME_SIZE
    pixelsPerUnit = height / (2 * CAMERA_DISTANCE * math.tan(math.radians(VERTICAL_FOV / 2)))
    centers = {name: round(width / 2 + x * pixelsPerUnit) for name, x in PATCHES.items()}
    sums = {name: [0, 0, 0] for name in PATCHES}
    rowsSampled = 0
    for y, (frameWidth, frameHeight, channels, row) in enumerate(PngRows(image.read_bytes())):
        if (width, height) != (frameWidth, frameHeight):
            raise ValueError(f"{image}: expected a {width} x {height} capture")
        if y > height // 2 + PATCH_RADIUS:
            break
        if y < height // 2 - PATCH_RADIUS:
            continue
        rowsSampled += 1
        for name, x in centers.items():
            first = (x - PATCH_RADIUS) * channels
            stop = (x + PATCH_RADIUS + 1) * channels
            for channel in range(3):
                sums[name][channel] += sum(row[first + channel:stop:channels])
    if not rowsSampled:
        raise ValueError(f"{image}: found no RGB(A) samples")
    count = rowsSampled * (2 * PATCH_RADIUS + 1)
    return {name: [round(value / count, 2) for value in values] for name, values in sums.items()}


def Check(images: list[Path]) -> bool:
    passed = True
    for image in images:
        rgb = Measure(image)
        # Each panel samples opposite halves of the sheen color map. Mirrored
        # UV1 puts corresponding colors at the outside and inside of the pair.
        redMinusBlue = {name: red - blue for name, (red, _, blue) in rgb.items()}
        strong = all(abs(value) >= 8 for value in redMinusBlue.values())
        opposite = redMinusBlue["left outer"] * redMinusBlue["left inner"] < 0
        mirrored = all(redMinusBlue[f"left {side}"] * redMinusBlue[f"right {side}"] > 0
                       for side in ("outer", "inner"))
        ok = strong and opposite and mirrored
        print(json.dumps({"capture": str(image), "rgb": rgb, "mirroredSheen": ok}))
        passed &= ok
    return passed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    stage = commands.add_parser("stage")
    stage.add_argument("project", type=Path)
    check = commands.add_parser("check")
    check.add_argument("images", type=Path, nargs="+")
    args = parser.parse_args()
    if args.command == "stage":
        Stage(args.project)
        return 0
    return 0 if Check(args.images) else 1


if __name__ == "__main__":
    raise SystemExit(main())
