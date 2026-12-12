#!/usr/bin/env python3
"""Build opengine-core.gepak: the engine's own content the web library's module fetches.

ge_create (Apps/WebLibrary/Source/AbiLifecycle.cpp) fetches opengine-core.gepak from beside
the module's glue and unpacks it at the module's file system root "/", where the module runs
with its asset root at /Assets and its workspace at /.workspace. This docstring is the one
definition of what the pack holds; build_engine_pack writes exactly this, and
test_engine_pack.py checks a built pack against the list below (one pattern per line, `*`
within a path segment, `**` across segments, `!` marking a pattern at least one file must
match):

Layout:
    Assets/RenderPipelines/Web.rendergraph !   the render pipeline ge_create loads, the
                                               library's own (Apps/WebLibrary/Assets)
    Assets/Shaders/Adapters/** !               the engine GLSL the material pipeline composes
    Assets/Shaders/Includes/** !               against and hashes to address the cooked
    Assets/Shaders/Particles/** !              variant cache (export_web_player.kEngineShaderDirs)
    Assets/Shaders/Surfaces/** !
    Assets/Shaders/GPUFogParticles/Surfaces/** ! package shader mounts
    Assets/Shaders/CBT/** !                     (export_web_player.kPackageShaderMounts)
    Assets/Shaders/TerrainGrass/** !
    Assets/Shaders/EZTree/** !
    Assets/Shaders/VertexModifiers/** !
    Assets/Shaders/*.shaderpkg !               the built-in shader packages, each with its WGSL
    Assets/Shaders/*.wgsl !                    chunks, and the bare-stage WGSL files the
    Assets/Shaders/**/*.wgsl                   pipeline's sky lighting (IBL) loads by name
                                               (builtin_shader_cook.py)
    Assets/Shaders/**/*.shaderpkg
    Packages/*/package.json !                  runtime package aliases for post effects
    Packages/*/Assets/** !                    their authored assets
    Assets/Fonts/Roboto-Regular.ttf !          the UI fallback font: a page has no system fonts
    Assets/SkeletonProfiles/*.profile.json !   the engine's skeleton profiles (Engine/Assets/SkeletonProfiles):
                                               every model load resolves the humanoid one
    Assets/Textures/Sky/MoonPhases/moon_full.png ! the moon the sky pass draws (SkyRenderer.h)
    .workspace/.Cache/Shaders/program-index.bin !  the material variant cache's program index, cooked by
                                               MaterialVariantCook --web --verify over the seed
                                               project (the engine's default PBR and the
                                               synthetic documents included)
    .workspace/.Cache/Shaders/**               the rest of that cache: what the index names no program for

Every program the index names is not in the pack. It is its own file in the programs folder
beside the pack, opengine-core-programs/<key>.shaderpkg, which the web library fetches when a
material first needs it (docs/development/web-cooked-program-fetch.mdx). <key> is the program's
cache directory name.

Every .shaderpkg in the pack and the programs folder carries its stages as WGSL and keeps
SPIR-V only for a stage the cook gave no WGSL, because a browser reads nothing else.

The seed project's materials are cooked beside the engine's own documents. The library graph
uses the shared web post-effect packages, with sky image-based lighting and software DDGI.

    python3 Tools/Web/engine_pack.py --out opengine-core.gepak --build-tree build/vs2026-x64-local
"""

from __future__ import annotations

import argparse
import shutil
import struct
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import builtin_shader_cook  # noqa: E402
import export_web_player  # noqa: E402
import content_archive  # noqa: E402

kRepoRoot = Path(__file__).resolve().parents[2]
kSeedProject = kRepoRoot / "Tools" / "Web" / "smoke-project"
kPipeline = Path("Assets") / "RenderPipelines" / "Web.rendergraph"
kPipelineSource = kRepoRoot / "Apps" / "WebLibrary" / kPipeline
# The stage shaders the engine loads by bare name: the BRDF LUT and the sky capture chain of the
# IBLGen pass, whose cube faces draw with the full-screen vertex stage, then GPU skinning and the
# humanoid retarget kernel.
kPackStageShaders = ("brdf_lut.comp", "fullscreen_noinput.vert", "sky_capture_cube.frag",
                     "sky_diffuse_convolve.comp", "sky_env_mip_downsample.comp", "sky_specular_prefilter.comp",
                     "animation_skinning.comp", "retarget_full.comp")
# The built-in shader packages the pack cooks.
kPackPackages = builtin_shader_cook.kPackages | builtin_shader_cook.kLibraryPackages
kEngineShaders = kRepoRoot / "Engine" / "Modules" / "Rendering" / "Shaders"
kShaderCook = kRepoRoot / "Tools" / "ShaderCook" / "shadercook.py"
kFont = kRepoRoot / export_web_player.kFallbackFont
kEngineContent = kRepoRoot / "Engine"
kSkeletonProfiles = Path("Assets") / "SkeletonProfiles"
kMoonTexture = Path("Assets") / "Textures" / "Sky" / "MoonPhases" / "moon_full.png"
kToolConfigs = ("DebugFast", "Release", "RelWithDebInfo", "Debug")
kVariantCache = Path(".workspace") / ".Cache" / "Shaders"
kProgramIndexPath = (kVariantCache / "program-index.bin").as_posix()
# kShaderProgramIndexVersion (ShaderProgramIndex.h): the layout ReadProgramIndex reads.
kProgramIndexVersion = 4
# The folder beside the pack the web library fetches programs from (CookedProgramFetches::kProgramFolder).
kProgramFolder = "opengine-core-programs"


class EnginePackError(Exception):
    """An engine pack that cannot be built as the layout defines it."""


def Layout() -> list[tuple[str, bool]]:
    """The docstring's layout: (pattern, required) per line."""
    lines = __doc__.split("Layout:\n", 1)[1].split("\n\n", 1)[0].splitlines()
    layout = []
    for line in lines:
        fields = line.split()
        if not fields or "/" not in fields[0] and not fields[0].startswith("."):
            continue
        layout.append((fields[0], len(fields) > 1 and fields[1] == "!"))
    return layout


def ReadProgramIndex(index: bytes) -> tuple[list[str], list[str]]:
    """The source identities and the package paths a program index records (layout:
    ShaderProgramIndex.cpp). Package paths are relative to the cache root that holds the index."""
    magic, version, inputsLength = struct.unpack_from("<8sII", index, 0)
    if magic != b"GEPRGIDX" or version != kProgramIndexVersion:
        raise ValueError(f"not a version {kProgramIndexVersion} program index (magic {magic!r}, version "
                         f"{version}): read the layout ShaderProgramIndex.cpp writes")
    offset = 16 + inputsLength + 1  # the compile inputs, then the cook's device shader inputs (one byte)

    def String() -> str:
        nonlocal offset
        (length,) = struct.unpack_from("<I", index, offset)
        text = index[offset + 4:offset + 4 + length].decode("utf-8")
        offset += 4 + length
        return text

    (count,) = struct.unpack_from("<Q", index, offset)
    offset += 8
    identities = []
    for _ in range(count):
        identities.append(String())
        offset += 8  # its u64 content hash
    (count,) = struct.unpack_from("<Q", index, offset)
    offset += 8
    packages = []
    for _ in range(count):
        offset += 8  # the u64 input key
        packages.append(String())
        offset += 1  # the entry's device shader inputs
    return identities, sorted(set(packages))


def ProgramFolderFor(pack: Path) -> Path:
    """The programs folder beside `pack`."""
    return Path(pack).parent / kProgramFolder


def MoveIndexedPrograms(staging: Path, programs: Path) -> int:
    """Moves every program the staged cache's index names out of `staging` into `programs`, as
    <key>.shaderpkg; returns how many it moved."""
    cache = staging / kVariantCache
    _, packages = ReadProgramIndex((staging / kProgramIndexPath).read_bytes())
    programs.mkdir(parents=True, exist_ok=True)
    for package in packages:
        source = cache / package
        if not source.is_file():
            raise EnginePackError(f"the program index names {package}, which the cook did not write")
        shutil.move(source, programs / f"{source.parent.name}.shaderpkg")
        if not any(source.parent.iterdir()):
            source.parent.rmdir()
    return len(packages)


def FindMaterialCook(buildTree: Path) -> Path:
    for config in kToolConfigs:
        for name in ("MaterialVariantCook.exe", "MaterialVariantCook"):
            candidate = buildTree / "bin" / config / "Tools" / name
            if candidate.is_file():
                return candidate
    raise EnginePackError(f"{buildTree} has no MaterialVariantCook: build that target in it "
                          "(configure with -DBUILD_TOOLS=ON).")


def build_engine_pack(out_path: Path, build_tree: Path, seed_project: Path = kSeedProject) -> list[str]:
    """Write the engine pack the module docstring defines to `out_path`, and its programs folder
    beside it (ProgramFolderFor), replacing one that is there.

    `build_tree` is a desktop build of this checkout with CompileShaderPkgs, MaterialVariantCook
    and ContentArchiveTool built: its Shaders/ directory holds the packages the WGSL cook
    transcodes, its MaterialVariantCook cooks the variant cache and its ContentArchiveTool writes
    the pack. `seed_project` provides
    the materials cooked beside the engine's own. Any cook failure raises. Returns the pack's
    paths, sorted.
    """
    out_path = Path(out_path)
    build_tree = Path(build_tree)
    seed_project = Path(seed_project)
    shaderpkgDir = build_tree / "Shaders"
    if not any(shaderpkgDir.glob("*.shaderpkg")):
        raise EnginePackError(f"{shaderpkgDir} holds no .shaderpkg: build CompileShaderPkgs in {build_tree}.")
    materialCook = content_archive.FindTool(build_tree, "MaterialVariantCook")
    archiveTool = content_archive.FindTool(build_tree, "ContentArchiveTool")

    staging = Path(tempfile.mkdtemp(prefix="engine_pack_"))
    try:
        export_web_player.CopyEngineRuntimeAssets(kEngineShaders, kFont, staging)
        (staging / kPipeline).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(kPipelineSource, staging / kPipeline)
        shutil.copytree(kEngineContent / kSkeletonProfiles, staging / kSkeletonProfiles)
        (staging / kMoonTexture).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(kEngineContent / kMoonTexture, staging / kMoonTexture)

        failures = builtin_shader_cook.CookBuiltinPackages(
            shaderpkgDir, kEngineShaders, staging / export_web_player.kShaderAssetDir,
            packages=kPackPackages)
        for packageName, error in failures:
            print(f"engine_pack: FAILED {packageName}: {error.splitlines()[0] if error else ''}", file=sys.stderr)
        failures += builtin_shader_cook.CookStageShaders(
            kEngineShaders, staging / export_web_player.kShaderAssetDir,
            stages={name: builtin_shader_cook.kEditorStageShaders[name] for name in kPackStageShaders})
        if failures:
            failed = sorted({name for name, _ in failures})
            raise EnginePackError(f"built-in shader package(s) failed to cook: {', '.join(failed)}")

        export_web_player.CookMaterialVariants(materialCook, seed_project, kEngineShaders, kShaderCook, staging)
        reflector = builtin_shader_cook.FindShaderReflect(shaderpkgDir)
        builtin_shader_cook.StripShaderPkgSpirv(reflector, sorted(staging.rglob("*.shaderpkg")))
        programs = ProgramFolderFor(out_path)
        shutil.rmtree(programs, ignore_errors=True)
        MoveIndexedPrograms(staging, programs)
        paths = export_web_player.StagedRelativePaths(staging)
        content_archive.Pack(archiveTool, staging, paths, out_path)
        return paths
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=Path, required=True, help="the .gepak file to write")
    parser.add_argument("--build-tree", type=Path, required=True,
                        help="a desktop build of this checkout with CompileShaderPkgs, MaterialVariantCook and "
                             "ContentArchiveTool built")
    parser.add_argument("--seed-project", type=Path, default=kSeedProject)
    args = parser.parse_args()
    try:
        paths = build_engine_pack(args.out, args.build_tree, args.seed_project)
    except (EnginePackError, export_web_player.ExportError, content_archive.ContentArchiveError) as error:
        print(f"engine_pack: {error}", file=sys.stderr)
        return 1
    programs = sorted(ProgramFolderFor(args.out).iterdir())
    print(f"engine_pack: {args.out}: {len(paths)} files, {args.out.stat().st_size} bytes; "
          f"{ProgramFolderFor(args.out)}: {len(programs)} programs, {sum(p.stat().st_size for p in programs)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
