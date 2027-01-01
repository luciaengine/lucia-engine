#!/usr/bin/env python3
"""Stage a managed Web Editor build as a static site folder, and check that it is complete.

    python3 Tools/Web/stage_web_editor.py --bin <wasm-release build>/bin --out <site folder> \\
        --revision <commit>

`--bin` is the folder the WebEditor target writes with GE_WEB_MANAGED_EDITOR=ON: WebEditor.html,
WebEditorManaged.mjs, _framework/, the logo and THIRD_PARTY_NOTICES.md. The output folder holds:

    index.html                    the editor page; it loads managed-<hash>/WebEditorManaged.mjs
    managed-<hash>/               the module and _framework/; <hash> is the content hash of both
    lucia-editor-logo.webp        the loading logo
    THIRD_PARTY_NOTICES.md
    revision.txt                  the engine commit, one line

Only index.html, the logo, the notices and revision.txt keep their names from build to build, so
a host can serve everything under managed-<hash>/ as immutable. The script refuses a build that
misses a file the .NET boot configuration names, a preload package whose size does not match its
manifest, and a preload without the cooked shader packages or the material variant index.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import re
import shutil
import sys
from pathlib import Path

kModule = "WebEditorManaged.mjs"
kPage = "WebEditor.html"
kLogo = "lucia-editor-logo.webp"
kNotices = "THIRD_PARTY_NOTICES.md"
kStartupPackage = "dotnet.native.data"
kProgramFolder = "shader-programs"
kVariantIndex = "/.Cache/Shaders/program-index.bin"
kHashLength = 12


class StageError(Exception):
    pass


def BootConfig(loader: Path) -> dict:
    source = loader.read_text(encoding="utf-8")
    begin = source.find("/*json-start*/")
    end = source.find("/*json-end*/", begin)
    if begin < 0 or end < 0:
        raise StageError(f"{loader} holds no boot configuration between /*json-start*/ and /*json-end*/")
    return json.loads(source[begin + len("/*json-start*/"):end])


def CollectNames(node, names: set[str]) -> None:
    if isinstance(node, dict):
        if isinstance(node.get("name"), str):
            names.add(node["name"])
        for value in node.values():
            CollectNames(value, names)
    elif isinstance(node, list):
        for value in node:
            CollectNames(value, names)


def BootFiles(boot: dict) -> list[str]:
    """The _framework paths the loader fetches. A satellite assembly sits in its culture's folder."""
    resources = dict(boot.get("resources", {}))
    satellites = resources.pop("satelliteResources", {})
    names: set[str] = set()
    CollectNames(resources, names)
    CollectNames(boot.get("luciaScriptCompiler", []), names)
    for culture, entries in satellites.items():
        names.update(f"{culture}/{entry['name']}" for entry in entries)
    return sorted(names)


def PreloadManifests(native: Path) -> dict[str, dict]:
    """The loadPackage manifests in the native glue, by the package file each one fetches."""
    source = native.read_text(encoding="utf-8")
    decoder = json.JSONDecoder()
    manifests = {}
    for call in re.finditer(r"^  loadPackage\(", source, re.MULTILINE):
        manifest, end = decoder.raw_decode(source, call.end())
        package = re.match(r'\s*,\s*"([^"]+)"\s*\)', source[end:end + 200])
        manifests[package.group(1) if package else kStartupPackage] = manifest
    return manifests


def FrameworkProblems(framework: Path) -> list[str]:
    loader = framework / "dotnet.js"
    if not loader.is_file():
        return [f"{loader} is missing"]
    boot = BootConfig(loader)
    resources = boot.get("resources", {})
    problems = [f"_framework/{name} is in the boot configuration but missing"
                for name in BootFiles(boot) if not (framework / name).is_file()]
    if len(resources.get("wasmNative", [])) != 1 or len(resources.get("jsModuleNative", [])) != 1:
        return problems + ["the boot configuration must name one native wasm module and one native glue"]
    native = framework / resources["jsModuleNative"][0]["name"]
    if not native.is_file():
        return problems
    manifests = PreloadManifests(native)
    path = framework / kStartupPackage
    if kStartupPackage not in manifests:
        problems.append(f"the native glue loads no {kStartupPackage}")
    elif not path.is_file():
        problems.append(f"_framework/{kStartupPackage} is missing")
    elif manifests[kStartupPackage]["remote_package_size"] != path.stat().st_size:
        problems.append(f"_framework/{kStartupPackage} is {path.stat().st_size} bytes, "
                        f"its manifest says {manifests[kStartupPackage]['remote_package_size']}")
    startup = [entry["filename"] for entry in manifests.get(kStartupPackage, {}).get("files", [])]
    if not any(re.fullmatch(r"/Assets/Shaders/[^/]+\.shaderpkg", name) for name in startup):
        problems.append(f"{kStartupPackage} holds no cooked shader package under /Assets/Shaders")
    if kVariantIndex not in startup:
        problems.append(f"{kStartupPackage} holds no material variant index ({kVariantIndex})")
    programs = framework / kProgramFolder
    if not programs.is_dir() or not any(programs.glob("*.shaderpkg")):
        problems.append(f"_framework/{kProgramFolder} holds no cooked shader programs")
    return problems


def FileDigest(path: Path) -> bytes:
    digest = hashlib.sha256()
    with path.open("rb") as file:
        for chunk in iter(lambda: file.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.digest()


def ContentHash(files: list[tuple[str, Path]], hashFile=FileDigest) -> str:
    """Hash every staged byte in path order. hashFile may run on different workers."""
    digest = hashlib.sha256()

    def batch(entries):
        return [(relative, hashFile(path)) for relative, path in entries]

    # Group small shader packages so scheduling does not dominate their reads.
    # map yields in input order even if a later group finishes first.
    if len(files) <= 16:
        for relative, content in batch(files):
            digest.update(relative.encode() + b"\0" + content)
    else:
        with ThreadPoolExecutor(max_workers=4) as readers:
            groups = (files[i:i + 16] for i in range(0, len(files), 16))
            for group in readers.map(batch, groups):
                for relative, content in group:
                    digest.update(relative.encode() + b"\0" + content)
    return digest.hexdigest()[:kHashLength]


def Stage(binDir: Path, out: Path, revision: str, *, cloneFramework=None, hashFile=FileDigest) -> str:
    """Write the site folder and return the name of its module folder."""
    if not re.fullmatch(r"[0-9a-f]{40}", revision):
        raise StageError(f"the revision '{revision}' is not a full commit hash")
    missing = [name for name in (kPage, kModule, kLogo, kNotices) if not (binDir / name).is_file()]
    if missing:
        raise StageError(f"{binDir} has no {', '.join(missing)}: build WebEditor in a wasm-release "
                         "tree configured with -DGE_WEB_MANAGED_EDITOR=ON")
    framework = binDir / "_framework"
    problems = FrameworkProblems(framework)
    if problems:
        raise StageError("the managed editor build is incomplete:\n  " + "\n  ".join(problems))
    page = (binDir / kPage).read_text(encoding="utf-8")
    script = f'<script type="module" src="{kModule}"></script>'
    if page.count(script) != 1:
        raise StageError(f"{kPage} does not load {kModule} exactly once")
    if out.exists() and any(out.iterdir()):
        raise StageError(f"{out} is not empty")

    files = [(kModule, binDir / kModule)]
    recovery = binDir / "recovery.mjs"
    if recovery.is_file():
        files.append((recovery.name, recovery))
    elif "./recovery.mjs" in (binDir / kModule).read_text(encoding="utf-8"):
        raise StageError("Missing WebEditor local recovery module")
    files += sorted((path.relative_to(binDir).as_posix(), path)
                    for path in framework.rglob("*") if path.is_file())
    # Name the folder from its own bytes, including any data copied with a native snapshot.
    pending = out / ".managed"
    pending.mkdir(parents=True)
    cloned = cloneFramework and cloneFramework(framework, pending / "_framework")
    if cloned:
        shutil.copyfile(binDir / kModule, pending / kModule)
        if recovery.is_file():
            shutil.copyfile(recovery, pending / recovery.name)
    else:
        for relative, path in files:
            target = pending / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, target)
    staged = [(relative, pending / relative) for relative, _ in files]
    managed = f"managed-{ContentHash(staged, hashFile)}"
    pending.rename(out / managed)
    stagedPage = (
        page.replace(script, f'<script type="module" src="{managed}/{kModule}"></script>')
        .replace(f'href="{kModule}"', f'href="{managed}/{kModule}"')
        .replace('href="_framework/', f'href="{managed}/_framework/')
    )
    if recovery.is_file():
        shutil.copyfile(Path(__file__).with_name("lucia-offline.js"), out / "lucia-offline.js")
        stagedPage = stagedPage.replace("<head>", '<head><meta name="lucia-offline" content="1">'
                                       '<script>performance.setResourceTimingBufferSize(12000)</script>', 1)
    (out / "index.html").write_text(stagedPage, encoding="utf-8")
    shutil.copyfile(binDir / kLogo, out / kLogo)
    shutil.copyfile(binDir / kNotices, out / kNotices)
    (out / "revision.txt").write_text(revision + "\n", encoding="utf-8")
    return managed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bin", type=Path, required=True, help="the wasm-release tree's bin folder")
    parser.add_argument("--out", type=Path, required=True, help="a new or empty folder for the site")
    parser.add_argument("--revision", required=True, help="the engine commit the build was made from")
    args = parser.parse_args()
    try:
        managed = Stage(args.bin, args.out, args.revision)
    except StageError as error:
        print(f"stage_web_editor: {error}", file=sys.stderr)
        return 1
    files = [path for path in args.out.rglob("*") if path.is_file()]
    print(f"stage_web_editor: {len(files)} files, {sum(path.stat().st_size for path in files)} bytes, "
          f"module folder {managed}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
