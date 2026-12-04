#!/usr/bin/env python3
"""Prepare fixed-detail and automatic LOD runs from the 100,000-rock benchmark project."""

import argparse
import json
import re
import shutil
import tempfile
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[3]
FORWARD_PLUS = Path("RenderPipelines/ForwardPlus.rendergraph")
ROCKFIELD_PIPELINE = FORWARD_PLUS.with_name("RockfieldNoPrepass.rendergraph")
ROCK_COUNT = 100_000
FIXED_BIAS = "LODGroup.Bias = 16"
DETAIL_BIAS = "LODGroup.Bias = 1"
ENTITY = re.compile(r'^(\[entity id="([^"]+)"\][ \t]*\n)', re.MULTILINE)
ROCK_ID = re.compile(r"rock_\d+")
FORCED_LOD = re.compile(r"^LODGroup\.Bias = 16[ \t]*$", re.MULTILINE)


def rockfield_detail_scene(source):
    """Replace the forced bias on each rock, keeping other authored entities intact."""
    sections = ENTITY.split(source)
    rocks = set()
    for index in range(2, len(sections), 3):
        entity_id = sections[index]
        if not ROCK_ID.fullmatch(entity_id):
            continue
        if entity_id in rocks:
            raise ValueError(f"Duplicate rock entity {entity_id}")
        rocks.add(entity_id)
        sections[index + 1], count = FORCED_LOD.subn(DETAIL_BIAS, sections[index + 1])
        if count != 1:
            raise ValueError(f"{entity_id} must have one '{FIXED_BIAS}' line")
    if len(rocks) != ROCK_COUNT:
        raise ValueError(f"Expected {ROCK_COUNT:,} rocks, found {len(rocks):,}")
    return sections[0] + "".join(
        sections[index] + sections[index + 2] for index in range(1, len(sections), 3)
    )


def rockfield_no_prepass(config, assets):
    """Use the stock graph with its camera prepass disabled."""
    if config.get("renderPipeline") not in (None, "", FORWARD_PLUS.as_posix()) or (assets / FORWARD_PLUS).exists():
        raise ValueError("--no-prepass requires the stock ForwardPlus render graph")
    pipeline = json.loads((REPO_ROOT / "Engine/Assets" / FORWARD_PLUS).read_text(encoding="utf-8"))
    nodes = [node for node in pipeline["passes"] if node["type"] == "DepthPrepass"]
    if len(nodes) != 1 or not nodes[0].get("enabled", True):
        raise ValueError("Expected one enabled camera depth prepass in the stock graph")
    nodes[0]["enabled"] = False
    return pipeline


def prepare(source, output, *, no_prepass=False):
    source, output = source.resolve(), output.resolve()
    if output.exists() or source in output.parents:
        raise ValueError("Choose a new output directory outside the source project")
    config_file = source / "game.config"
    config = json.loads(config_file.read_text(encoding="utf-8"))
    scene_path = Path(config["startupScene"])
    assets = (source / "Assets").resolve()
    scene_file = (assets / scene_path).resolve()
    if assets not in scene_file.parents or scene_path.is_absolute() or scene_file.suffix != ".scene":
        raise ValueError("startupScene must name a scene within Assets")
    detail_path = scene_path.with_name(f"{scene_path.stem}AutoLOD.scene")
    fixed_config = "game-fixed-lod0.config"
    if (assets / detail_path).exists() or (source / fixed_config).exists():
        raise ValueError("The source project already contains a comparison output")
    pipeline = None
    if no_prepass:
        if (assets / ROCKFIELD_PIPELINE).exists() or (source / "game-with-prepass.config").exists():
            raise ValueError("The source project already contains a prepass comparison output")
        pipeline = rockfield_no_prepass(config, assets)
    contents = scene_file.read_text(encoding="utf-8")
    detail_scene = rockfield_detail_scene(contents)

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=f".{output.name}-", dir=output.parent) as temp:
        prepared = Path(temp) / "project"
        shutil.copytree(source, prepared)
        (prepared / "Assets" / detail_path).write_text(detail_scene, encoding="utf-8")
        (prepared / "game.config").rename(prepared / fixed_config)
        config["startupScene"] = detail_path.as_posix()
        if pipeline is not None:
            graph_file = prepared / "Assets" / ROCKFIELD_PIPELINE
            graph_file.parent.mkdir(parents=True, exist_ok=True)
            graph_file.write_text(json.dumps(pipeline, indent=2) + "\n", encoding="utf-8")
            (prepared / "game-with-prepass.config").write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
            config["renderPipeline"] = ROCKFIELD_PIPELINE.as_posix()
        (prepared / "game.config").write_text(json.dumps(config, indent=2) + "\n", encoding="utf-8")
        prepared.rename(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Fixed-LOD0 Rockfield project with its assets")
    parser.add_argument("output", type=Path, help="New project directory")
    parser.add_argument("--no-prepass", action="store_true", help="Disable the camera prepass in the Rockfield copy")
    args = parser.parse_args()
    try:
        prepare(args.source, args.output, no_prepass=args.no_prepass)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
