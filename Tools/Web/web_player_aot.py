"""Publish a game's C# systems and the Player into one Mono WebAssembly module."""

import base64
import hashlib
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from link_managed_editor import editor_inputs, preserve_mono_exports, replace_once, write_link_inputs

ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / "Managed/WebPlayer"
RECEIPT = "WebPlayer.link.json"


def record_link(command):
    arguments = []
    for arg in command[1:]:
        arguments.extend(shlex.split(Path(arg[1:]).read_text()) if arg.startswith("@") else [arg])
    output, _, objects, options = editor_inputs(arguments)
    subprocess.run(command, check=True)
    inputs = [str(path) for path in objects if path.name != "WebEntry.cpp.o"]
    if len(inputs) == len(objects):
        raise RuntimeError("The Web Player link is missing its standalone entry point.")
    output.with_name(RECEIPT).write_text(json.dumps({
        "objects": inputs, "options": options, "threads": "-pthread" in arguments,
    }))


def game_sources(project):
    assets = project / "Assets"
    return sorted(path.resolve() for path in assets.rglob("*.cs")
                  if not {"Editor", "obj", "bin"}.intersection(path.relative_to(assets).parts[:-1]))


def configure_browser_host(framework, threaded):
    loader = framework / "dotnet.js"
    boot = loader.read_text()
    native, = (path for path in framework.glob("dotnet.native.*.js") if path.name in boot)
    original = native.read_text()
    source = preserve_mono_exports(original, "GeStartWebPlayer", "GeTickWebPlayer")
    if threaded:
        source = replace_once(source, 'new URL("dotnet.native.js", import.meta.url)',
                              'new URL(import.meta.url)')
    native.write_text(source)
    def digest(value):
        return base64.b64encode(hashlib.sha256(value.encode()).digest()).decode()

    loader.write_text(boot.replace(digest(original), digest(source)))


def publish(template, output, sources):
    receipt = template / RECEIPT
    if not receipt.is_file():
        raise RuntimeError(f"Rebuild the WebPlayer target to generate {receipt}.")
    link = json.loads(receipt.read_text())
    dotnet = shutil.which("dotnet")
    if not dotnet:
        raise RuntimeError("Install .NET 11 and run dotnet workload install wasm-tools.")
    with tempfile.TemporaryDirectory(prefix="lucia-player-aot-") as directory:
        # emcc computes source paths relative to its cache. Resolve macOS temp symlinks.
        build = Path(directory).resolve()
        refs = write_link_inputs(build, [Path(p) for p in link["objects"]], link["options"])
        doc = ET.parse(refs)
        for item in doc.findall(".//NativeFileReference"):
            if Path(item.get("Include")).name == "Lucia.Web.Player.Native.a":
                item.attrib.pop("ScanForPInvokes", None)
        files = ET.SubElement(doc.getroot(), "ItemGroup")
        for path in sources:
            ET.SubElement(files, "Compile", Include=str(path))
        doc.write(refs, encoding="utf-8")
        subprocess.run([dotnet, "publish", str(HOST / "Lucia.Web.Player.csproj"), "-c", "Release",
                        "-o", str(build / "publish"), "-p:LuciaPlayerInputs=" + str(refs),
                        "-p:ArtifactsPath=" + str(build / "artifacts"),
                        "-p:WasmCachePath=" + str(build / "cache"),
                        "-p:WasmEnableThreads=" + str(link["threads"]).lower()], check=True)
        framework = build / "publish/wwwroot/_framework"
        configure_browser_host(framework, link["threads"])
        shutil.copytree(framework, output / "_framework")
        shutil.copytree(build / "publish/MonoNotices", output / "MonoNotices")
    shutil.copy2(HOST / "main.mjs", output / "WebPlayer.mjs")
    html = replace_once((ROOT / "Tools/Web/shell.html").read_text(), "{{{ SCRIPT }}}",
                        '<script type="module" src="WebPlayer.mjs"></script>')
    (output / "WebPlayer.html").write_text(html)
    shutil.copy2(template / "THIRD_PARTY_NOTICES.md", output)
    return ["Lucia.Web.Player.dll"]


if __name__ == "__main__" and sys.argv[1] == "--record-link":
    record_link(sys.argv[2:])
