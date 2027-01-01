"""Incremental, validated WGSL cooks for local managed WebEditor previews."""

from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import re
import tempfile

import builtin_shader_cook as cook
from builtin_shader_cook import shadercook


def FileHash(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def Digest(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


def ReadCache(path):
    try:
        records = json.loads(path.read_text())
        return records if isinstance(records, dict) else {}
    except (OSError, ValueError):
        return {}


def SourceHashes(shaderSourceDir):
    # A newly added sibling can shadow a previous include. Track the search
    # inventory as well as the bytes of individual files in the closure.
    roots = {shaderSourceDir, *cook.kSharedShaderRoots}
    for base in cook.kExtraShaderRoots:
        roots.update(base.glob("*/Shaders"))
        roots.update(base.glob("*/Assets/Shaders"))
    return {str(p.resolve()): FileHash(p) for root in roots for p in root.rglob("*") if p.is_file()}


def CookPreview(shaderPkgDir, shaderSourceDir, outDir, packages, stages, reflector, manifest):
    tools = cook.FindToolchain()
    reflector = cook.FindShaderReflect(shaderPkgDir, reflector)
    files = [Path(__file__), Path(cook.__file__), Path(shadercook.__file__), reflector,
             *tools, shadercook.FindTool("spirv-opt", None)]
    hashes = SourceHashes(shaderSourceDir)
    version = Digest([[FileHash(path) if path else None for path in files],
                      sorted(hashes), str(shaderSourceDir), cook.kWebDefines])
    previous = ReadCache(manifest)
    results = {}

    def job(task):
        name, package = task
        output = name + (".shaderpkg" if package else ".wgsl")
        path = outDir / output
        if package:
            desktop = shaderPkgDir / output
            if not desktop.is_file():
                raise RuntimeError(f"Missing desktop package {desktop}")
            inputs = packages[name]
        else:
            inputs = {"": stages[name]}
        key = Digest([version, output, inputs, name in cook.kUnoptimizedStageShaders,
                      FileHash(desktop) if package else None])
        old = previous.get(output)
        if not isinstance(old, dict) or old.get("key") != key or not path.is_file() or old.get("hash") != FileHash(path):
            old = {}
        deps = old.get("files")
        if isinstance(deps, dict) and deps and all(k in hashes and hashes[k] == v for k, v in deps.items()):
            return output, old, "reused"

        def preprocess():
            # glslc emits #line markers for resolved includes, including nested
            # and conditional ones. Unknown paths force preprocessing next time.
            sources, paths = [], set()
            with tempfile.TemporaryDirectory() as temp:
                for kind, spec in inputs.items():
                    sourceName, defines = (spec, []) if isinstance(spec, str) else spec
                    source = cook.ResolveShaderSource(sourceName, shaderSourceDir)
                    stage = cook.kStageNames[kind] if package else cook.kStageByExtension[source.suffix]
                    roots = [shaderSourceDir, source.parent]
                    if not package:
                        roots.extend(cook.kSharedShaderRoots)
                    flat = Path(temp) / "stage.pp"
                    shadercook.Preprocess(source, stage, tools[0], cook.kWebDefines + defines, roots, flat)
                    sources.append([kind, stage, FileHash(flat)])
                    paths.add(str(source.resolve()))
                    markers = re.findall(r'^\s*#line\s+\d+\s+"([^"]+)"', flat.read_text(), re.MULTILINE)
                    paths.update(str(Path(marker).resolve()) for marker in markers)
                    if not markers and re.search(rb"\binclude\b", source.read_bytes()):
                        paths.add("")  # A preprocessor without path markers.
            return Digest(sources), {p: hashes[p] for p in paths} if paths <= hashes.keys() else {}

        signature, deps = preprocess()
        if old.get("source") == signature:
            return output, dict(old, files=deps), "unchanged"
        if package:
            failures = cook.CookBuiltinPackages(shaderPkgDir, shaderSourceDir, outDir,
                                                 packages={name: inputs}, shaderReflect=reflector)
        else:
            failures = cook.CookStageShaders(shaderSourceDir, outDir, stages={name: stages[name]})
        if failures:
            raise RuntimeError(f"{name}: {failures[0][1]}")
        if preprocess()[0] != signature:
            raise RuntimeError(f"Shader changed during cook, retry the preview build: {name}")
        record = {"key": key, "files": deps, "source": signature, "hash": FileHash(path)}
        return output, record, "cooked"

    counts = {"cooked": 0, "unchanged": 0, "reused": 0}
    tasks = [(name, True) for name in packages] + [(name, False) for name in stages]
    # Jobs have separate outputs and scratch directories. Limit concurrency
    # while the original editor and the native build are running.
    with ThreadPoolExecutor(max_workers=4) as pool:
        for output, record, status in pool.map(job, tasks):
            results[output] = record
            counts[status] += 1
    # Only retire previously generated files inside this output directory.
    for path in outDir.rglob("*"):
        name = path.relative_to(outDir).as_posix()
        if name in previous and name not in results and path.suffix in (".shaderpkg", ".wgsl"):
            path.unlink()
    manifest.parent.mkdir(parents=True, exist_ok=True)
    temp = manifest.with_suffix(".tmp")
    temp.write_text(json.dumps(results, sort_keys=True))
    temp.replace(manifest)
    print("WebEditor preview shaders: " + ", ".join(f"{n} {k}" for k, n in counts.items()))
