"""Repack only pre-existing macOS editor UI resources on a warm local watcher."""

import hashlib
from pathlib import Path
import subprocess

from editor_process import _check_copy
from prepare_engine_change import git, require


CODESIGN = "/usr/bin/codesign"
EDITOR_UI = Path("Apps/Editor/Assets/UI")
CONTROL_UI = Path("Engine/Modules/UI/Assets/UI")


def staged_path(root, path):
    # These are byte-for-byte staging operations in Apps/Editor/CMakeLists.txt.
    if path.suffix not in (".css", ".uxml", ".xml") or path.is_absolute() or ".." in path.parts:
        return None
    for folder, alternate in ((EDITOR_UI, CONTROL_UI), (CONTROL_UI, EDITOR_UI)):
        if path.is_relative_to(folder):
            relative = path.relative_to(folder)
            other = root / alternate / relative
            if other.exists() or other.is_symlink() or relative.name in ("UIDemoPanel.xml", "UIDemoPanel.css"):
                return None
            return Path("Contents/Resources/Assets/UI") / relative
    parts = path.parts
    if (parts[0] == "Packages" and
            (parts[2:4] == ("Assets", "UI") or parts[2:5] == ("Assets", "Editor", "UI"))):
        return path  # Resolve the package root from the verified bundle.
    return None


def replacements(root, before, after):
    """Return a complete plan or decline. Never treat a mixed edit as a resource-only change."""
    # A clean tree after a dirty native compile needs CMake to refresh the executable stamp.
    if not after:
        return {}
    files = {}
    for name in sorted(before.keys() | after.keys()):
        if before.get(name) == after.get(name):
            continue
        target = staged_path(root, Path(name))
        source = root / name
        if not target or target in files or source.resolve() != source or not source.is_file():
            return {}
        info = source.stat()
        if info.st_nlink != 1 or info.st_mode & 0o111:
            return {}
        for change in (before.get(name), after.get(name)):
            if change and (change[0] not in (" M", "M ", "MM") or change[1] != info.st_mode):
                return {}
        data = source.read_bytes()
        if name in after:
            if hashlib.sha256(data).hexdigest() != after[name][2]:
                return {}
        elif git(root, "hash-object", "--stdin", data=data) != git(root, "rev-parse", "HEAD:" + name):
            return {}
        files[target] = data
    return files


def bundle_target(app, path):
    if path.parts[0] != "Packages":
        return path
    # Gatekeeper-compatible builds stage Packages under Resources. Older previews use MacOS.
    roots = [Path("Contents/Resources"), Path("Contents/MacOS")]
    present = [root for root in roots if (app / root / "Packages").is_dir()]
    require(len(present) == 1, "Missing or ambiguous package location in the prior editor.")
    return present[0] / path


def repack(worker, app, files):
    """Validate the copy before changing anything. Only sign a private, already ad-hoc editor."""
    _check_copy(app, bundle=True)
    identity = subprocess.run([CODESIGN, "-dv", str(app)], capture_output=True, timeout=15, check=True)
    details = identity.stderr.splitlines()
    require(b"Identifier=com.luciaengine.editor" in details and b"Signature=adhoc" in details,
            "The fast UI build needs an ad-hoc Lucia editor.")
    verify = [CODESIGN, "--verify", "--deep", "--strict", str(app)]
    worker.run("packaging", verify)
    files = {bundle_target(app, path): data for path, data in files.items()}
    nested = []
    for path, data in files.items():
        dest = app / path
        require(dest.resolve() == dest and dest.is_file() and dest.stat().st_nlink == 1
                and not dest.stat().st_mode & 0o111, "Expected an existing regular UI file.")
        dest.write_bytes(data)
        # macOS signs each package resource under MacOS individually, unlike ordinary Resources.
        if path.is_relative_to("Contents/MacOS"):
            nested.append(str(dest))
    if nested:
        worker.run("packaging", [CODESIGN, "--force", "--sign", "-", *nested])
    worker.run("packaging", [CODESIGN, "--force", "--sign", "-",
                            "--preserve-metadata=entitlements,flags,identifier,requirements", str(app)])
    worker.run("packaging", verify)
    for path, data in files.items():
        require((app / path).read_bytes() == data, "Signed UI file differs from the edit.")
