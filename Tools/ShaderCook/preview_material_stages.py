"""Cook validated WebEditor material stages once per effective GLSL input."""

from concurrent.futures import ThreadPoolExecutor
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import sys
import tempfile
import threading

import shadercook


def Toolchain():
    tools = []
    digest = sha256()
    for name in ("glslc", "naga", "tint", "spirv-opt", "spirv-val"):
        path = shadercook.FindTool(name, None)
        if not path:
            raise shadercook.CookError(f"Missing required shader tool {name}")
        tools.append(path)
    for path in [Path(__file__), Path(shadercook.__file__), *tools]:
        digest.update(sha256(path.read_bytes()).digest())
    return tools[:3], digest.digest()


def ReadStage(path, key):
    try:
        record = path.read_bytes()
    except OSError:
        return None
    data = record[32:]
    if data and sha256(key + data).digest() == record[:32]:
        return data
    return None


def Publish(path, key, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as stream:
        temp = Path(stream.name)
        try:
            stream.write(sha256(key + data).digest())
            stream.write(data)
            stream.close()
            os.replace(temp, path)
        finally:
            temp.unlink(missing_ok=True)


def Cook(rows, cache, jobs):
    tools, version = Toolchain()
    locks = [threading.Lock() for _ in range(256)]

    def Translate(task):
        row, suffix = task
        root = Path(row["dir"])
        source = root / ("stage." + suffix)
        out = root / (suffix + ".wgsl")
        stage = shadercook.kStageByExtension[source.suffix]
        roots = [Path(p) for p in row["roots"]]
        with tempfile.TemporaryDirectory(dir=root) as work:
            scratch = Path(work)
            flat = scratch / "preprocessed.glsl"
            # Always resolve conditional and newly shadowed includes. Only
            # diagnostic line markers may carry the random scratch path.
            shadercook.Preprocess(source, stage, tools[0], row["defines"], roots, flat)
            text = re.sub(rb'(?m)^([ \t]*#line[ \t]+[0-9]+[ \t]+)"[^"\r\n]*"',
                          rb'\1"stage"', flat.read_bytes())
            key = sha256(version + suffix.encode() + text).digest()
            path = cache / key.hex()[:2] / key.hex()
            with locks[key[0]]:
                data = ReadStage(path, key)
                if data:
                    out.write_bytes(data)
                    return 0
                shadercook.CookFile(source, stage, *tools, True, row["defines"], roots,
                                    out, scratch, preprocessed=flat)
                data = out.read_bytes()
                if not data:
                    raise shadercook.CookError("Shader compiler wrote an empty stage")
                Publish(path, key, data)
                return 1

    def Run(task):
        try:
            return Translate(task)
        except (OSError, shadercook.CookError) as error:
            raise shadercook.CookError(f"{task[0]['name']} ({task[1]}): {error}") from error

    tasks = ((row, ext) for row in rows for ext in ("vert", "frag"))
    with ThreadPoolExecutor(max_workers=max(1, jobs)) as pool:
        cooked = sum(pool.map(Run, tasks))
    return cooked, 2 * len(rows) - cooked


if __name__ == "__main__":
    try:
        rows = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
        cooked, reused = Cook(rows, Path(sys.argv[2]), int(sys.argv[3]))
        print(f"WebEditor material stages: {cooked} cooked, {reused} reused")
    except (OSError, shadercook.CookError) as error:
        sys.exit(str(error))
