"""Build and publish one managed Web Editor from a configured private checkout."""

import hashlib
import json
import re
import sys
import tempfile
import uuid
from pathlib import Path

from editor_process import clone_bundle
from prepare_engine_change import require, unique_object

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Web"))
import stage_web_editor as stage
sys.path.pop(0)

PRESET = "wasm-release"


def _local(path):
    require(path.resolve() == path, f"Unexpected link at {path}")
    return path


def build_directory(root):
    # The release workflow gives the managed editor a separate tree from the web player.
    editor = _local(root / "build" / "web-editor")
    if editor.exists():
        return editor
    preset = _local(root / "build" / PRESET)
    return preset if preset.exists() else editor


def _check_cache(root, output):
    cache = _local(output / "CMakeCache.txt")
    ninja = _local(output / "build.ninja")
    message = "Configure wasm-release in build/web-editor with GE_WEB_MANAGED_EDITOR=ON and threads enabled."
    require(cache.is_file() and ninja.is_file(), message)
    expected = dict(CMAKE_HOME_DIRECTORY=str(root), CMAKE_CACHEFILE_DIR=str(output),
                    CMAKE_GENERATOR="Ninja", CMAKE_BUILD_TYPE="Release", GE_WASM="ON",
                    GE_WEB_MANAGED_EDITOR="ON", GE_WASM_SINGLE_THREAD="OFF",
                    VCPKG_TARGET_TRIPLET="wasm32-emscripten")
    settings = re.findall(r"^(\w+):\w+=(.*)$", cache.read_text(), re.MULTILINE)
    actual = unique_object([(key, value) for key, value in settings if key in expected])
    require(actual == expected, message)
    with ninja.open() as rules:
        require(any(line.startswith("build WebEditor:") for line in rules), message)


def _entries(root):
    for path in sorted(root.iterdir()):
        require(not path.is_symlink() and (path.is_dir() or path.is_file()), f"Invalid Web Editor file {path}")
        yield path
        if path.is_dir():
            yield from _entries(path)


def _identity(info):
    return (info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns, info.st_ctime_ns, info.st_nlink)


def _digest(site, observed=None):
    digest = hashlib.sha256()
    for path in _entries(_local(site)):
        digest.update(path.relative_to(site).as_posix().encode() + b"\0")
        if path.is_dir():
            digest.update(b"/")
            continue
        info = path.stat()
        require(info.st_nlink == 1, "The published site contains a hard link.")
        if observed is not None and path.parent != site:
            saved = observed.pop(path.relative_to(site).parts[1:], None)
            require(saved and saved[0] == _identity(info), "Web Editor assets changed during staging.")
            content = saved[1]
        else:
            content = stage.FileDigest(path)
        digest.update(b"F" + content)
    require(not observed, "Web Editor assets disappeared during staging.")
    return digest.hexdigest()


def _stage(binary, site, base):
    # The official staging tool follows boot paths when checking the build.
    framework = _local(binary / "_framework")
    require(framework.is_dir(), "Missing managed Web Editor framework.")
    for name in (stage.kPage, stage.kModule, stage.kLogo, stage.kNotices):
        require(_local(binary / name).is_file(), f"Missing Web Editor output {name}")
    clone = clone_bundle
    for entry in _entries(framework):
        # The release stage omits empty folders and breaks hard links.
        if (entry.is_dir() and not any(entry.iterdir())) or (entry.is_file() and entry.stat().st_nlink != 1):
            clone = None

    # Only this private staging transaction may reuse digests. Every later verification
    # hashes the published bytes again, even if file names and metadata are unchanged.
    observed = {}

    def fingerprint(path):
        before = _identity(path.lstat())
        content = stage.FileDigest(path)
        require(_identity(path.lstat()) == before, "Web Editor assets changed while hashing.")
        observed[path.relative_to(site).parts[1:]] = (before, content)
        return content

    try:
        boot = stage.BootConfig(framework / "dotnet.js")
        for name in stage.BootFiles(boot):
            require(not Path(name).is_absolute() and ".." not in Path(name).parts,
                    "Managed boot paths must stay inside the framework.")
        stage.Stage(binary, site, base, cloneFramework=clone, hashFile=fingerprint)
        return _digest(site, observed)
    except (stage.StageError, KeyError, TypeError, AttributeError) as error:
        raise ValueError(f"Web Editor staging failed: {error}") from error


def build(worker, digest):
    output = build_directory(worker.root)
    _check_cache(worker.root, output)
    binary = _local(output / "bin")
    worker.run("building", ["cmake", "--build", str(output), "--target", "WebEditor", "-j", str(worker.args.jobs)])
    worker.check_source(digest)
    worker.record("packaging")
    version = uuid.uuid4().hex
    versions = _local(worker.folder / "versions")
    with tempfile.TemporaryDirectory(dir=worker.folder) as temp:
        site = Path(temp) / "site"
        web_digest = _stage(binary, site, worker.request["baseSha"])
        receipt = dict(worker.request, version=version, sourceDigest=digest, target="web",
                       webRoot=str(versions / version / "site"), webDigest=web_digest)
        (Path(temp) / "version.json").write_text(json.dumps(receipt))
        worker.check_source(digest)
        versions.mkdir(exist_ok=True)
        Path(temp).rename(versions / version)
    worker.record("ready", **receipt)


def verify(request, version, source_digest):
    require(isinstance(version, str) and re.fullmatch("[0-9a-f]{32}", version), "Invalid web version.")
    folder = Path(request["checkout"]).parent / "versions" / version
    site = folder / "site"
    try:
        record = _local(folder / "version.json")
        require(record.is_file() and record.stat().st_nlink == 1, "Invalid Web Editor receipt.")
        receipt = json.loads(record.read_bytes(), object_pairs_hook=unique_object)
        require(receipt == dict(request, version=version, sourceDigest=source_digest, target="web",
                                webRoot=str(site), webDigest=_digest(site)),
                "Web Editor files, request, sources or version receipt changed.")
        return receipt
    except (OSError, RuntimeError) as error:
        raise ValueError(f"Cannot verify the Web Editor version: {error}") from error
