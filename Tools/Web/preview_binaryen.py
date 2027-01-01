"""Local macOS WebEditor previews can reuse a byte-identical Asyncify transform."""

import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
import time


def configure(env, build):
    # The .NET SDK supplies DOTNET_EMSCRIPTEN_BINARYEN_ROOT to emcc. Its
    # EM_BINARYEN_ROOT override affects Binaryen only, never clang or wasm-ld.
    if sys.platform != "darwin" or "EM_BINARYEN_ROOT" in env or env.get("LUCIA_PREVIEW_BINARYEN_CACHE") == "0":
        return
    root = build.resolve() / "binaryen-preview"
    tools = root / "bin"
    tools.mkdir(parents=True, exist_ok=True)
    for tool in ("wasm-opt", "wasm-emscripten-finalize", "wasm-ctor-eval", "wasm-metadce",
                 "wasm-as", "wasm-dis", "wasm-split", "wasm2js"):
        launcher = tools / tool
        script = '#!/bin/sh\nexec "$LUCIA_PYTHON" "$LUCIA_BINARYEN_DRIVER" "$0" "$@"\n'
        if not launcher.exists() or launcher.read_bytes() != script.encode():
            launcher.write_text(script)
        if not os.access(launcher, os.X_OK):
            launcher.chmod(stat.S_IRWXU)
    env.update(EM_BINARYEN_ROOT=str(root), LUCIA_PYTHON=sys.executable,
               LUCIA_BINARYEN_DRIVER=str(Path(__file__).resolve()))


def digest(path):
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            value.update(chunk)
    return value.hexdigest()


def module_path(args):
    # Only the SDK's single-output, in-place pass. Maps, response files,
    # diagnostics, external pass lists and future flags must go to Binaryen.
    if args[:1] != ["--asyncify"] or args.count("-o") != 1:
        return None
    i = args.index("-o")
    if i < 2 or i + 1 >= len(args) or args[i-1] != args[i+1]:
        return None
    path = Path(args[i-1])
    if path.name != "dotnet.native.wasm":
        return None
    for flag in args[:i-1] + args[i+2:]:
        if flag in ("--asyncify", "--optimize-level=2", "--mvp-features", "--pass-arg=asyncify-propagate-addlist"):
            continue
        if flag.startswith("--enable-") and "=" not in flag:
            continue
        if flag.startswith("--pass-arg=asyncify-imports@") and flag.count("@") == 1 and "/" not in flag:
            continue
        return None
    return path


def copy_atomic(source, target, expected=None):
    with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as stream:
        temp = Path(stream.name)
    try:
        shutil.copyfile(source, temp)
        if expected is not None and digest(temp) != expected:
            return False
        if expected is not None:
            shutil.copymode(target, temp)
        os.replace(temp, target)
        return True
    finally:
        temp.unlink(missing_ok=True)


def optimize(command, module, library, cache):
    start = time.monotonic()
    try:
        identity = ["asyncify-v1", *command, digest(Path(command[0])), digest(library), digest(module)]
        key = hashlib.sha256(os.fsencode("\0".join(identity))).hexdigest()
        cache.mkdir(exist_ok=True)
        for hit in cache.glob(key + ".*.wasm"):
            if copy_atomic(hit, module, hit.name[len(key)+1:-5]):
                print(f"Preview Asyncify hit in {time.monotonic()-start:.2f}s", file=sys.stderr)
                return 0
            hit.unlink(missing_ok=True)
    except OSError:
        return subprocess.call(command)
    result = subprocess.call(command)
    if result:
        return result
    try:
        dest = cache / f"{key}.{digest(module)}.wasm"
        copy_atomic(module, dest)
        # Keep the new version and two recent alternatives for edit/revert.
        others = (p for p in cache.glob("*.*.wasm") if p != dest)
        for old in sorted(others, key=lambda p: p.stat().st_mtime_ns, reverse=True)[2:]:
            old.unlink(missing_ok=True)
    except OSError as error:
        print(f"Skipping preview cache write: {error}", file=sys.stderr)
    print(f"Preview Asyncify miss in {time.monotonic()-start:.2f}s", file=sys.stderr)
    return 0


if __name__ == "__main__":
    root = Path(os.environ["DOTNET_EMSCRIPTEN_BINARYEN_ROOT"])
    launcher = Path(sys.argv[1])
    command = [str(root / "bin" / launcher.name), *sys.argv[2:]]
    module = module_path(command[1:]) if launcher.name == "wasm-opt" else None
    if module is None or any(k.startswith(("BINARYEN_", "DYLD_")) and k != "BINARYEN_CORES" for k in os.environ):
        os.execv(command[0], command)
    sys.exit(optimize(command, module, root / "lib/libbinaryen.dylib", launcher.parents[1] / "cache"))
