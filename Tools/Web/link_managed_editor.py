#!/usr/bin/env python3
"""Link the threaded WebEditor objects into the .NET browser host."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import xml.etree.ElementTree as ET


def editor_inputs(arguments):
    """Keep editor Emscripten settings; let the .NET SDK own its entry point."""
    options = []
    objects = []
    output = None
    shell = None
    args = iter(arguments)
    for arg in args:
        if arg == "-o":
            output = Path(next(args)).resolve()
        elif arg == "--shell-file":
            shell = Path(next(args)).resolve()
        elif arg == "-s":
            setting = next(args)
            if setting.split("=")[0] not in {"INITIAL_MEMORY", "EXPORTED_RUNTIME_METHODS", "ENVIRONMENT", "PTHREAD_POOL_SIZE", "MALLOC"}:
                options.append("-s" + setting)
        elif arg in {"--pre-js", "--extern-pre-js", "--post-js", "--js-library", "--preload-file", "--embed-file", "--exclude-file"}:
            value = next(args)
            options.extend([arg, value])
        elif arg.endswith((".o", ".a")):
            objects.append(Path(arg).resolve())
        elif arg not in {"-O3", "-O2", "-O1", "-O0", "-DNDEBUG", "-fuse-ld=mold", "-pthread"}:
            options.append(arg)
    if output is None or shell is None or not objects:
        raise ValueError("WebEditor link command is missing its output, shell, or native inputs")
    return output, shell, objects, options


def compiler_libcxx(compiler):
    """Use the same C++ standard library as the engine's Emscripten headers."""
    # The managed workload supplies its own linker. Its libc++ can predate
    # symbols used by engine objects, including the exception from std::get.
    compiler = Path(shutil.which(compiler) or compiler).resolve()
    builder = compiler.with_name("embuilder" + (".bat" if compiler.suffix == ".bat" else ""))
    subprocess.run([str(builder), "build", "libc++-mt"], check=True)
    path = subprocess.check_output(
        [str(compiler), "-pthread", "--print-file-name=libc++-mt.a"], text=True
    ).strip()
    if not Path(path).is_absolute() or not Path(path).is_file():
        raise FileNotFoundError(f"Missing threaded libc++ for {compiler}")
    return Path(path)


def write_file(path, content):
    if not path.exists() or path.read_text() != content:
        path.write_text(content)


def write_link_inputs(build, objects, options):
    flags = build / "native-link.rsp"
    write_file(flags, "\n".join(map(shlex.quote, options)) + "\n")
    project = ET.Element("Project")
    group = ET.SubElement(project, "PropertyGroup")
    ET.SubElement(group, "EmccExtraLDFlags").text = "@" + str(flags)
    items = ET.SubElement(project, "ItemGroup")
    # Ninja invokes this launcher only after a native, managed, or preload input changes.
    # The SDK cannot see assets named inside emcc's nested response file.
    stamp = build / "native-inputs.stamp"
    stamp.touch()
    ET.SubElement(items, "_WasmLinkDependencies", {"Include": str(stamp)})
    for path in dict.fromkeys(objects):
        # Mono's static P/Invoke table maps this archive's basename to the managed library.
        attributes = {"Include": str(path), "ScanForPInvokes": "false"}
        if path.name in {"GameEngine.ECS.ABI.a", "GameEngine.Native.a"}:
            del attributes["ScanForPInvokes"]
        ET.SubElement(items, "NativeFileReference", attributes)
    refs = build / "NativeReferences.targets"
    write_file(refs, ET.tostring(project, encoding="unicode"))
    return refs


def replace_once(source, before, after):
    if source.count(before) != 1:
        raise ValueError("The pinned .NET browser glue changed: " + before.splitlines()[0])
    return source.replace(before, after)



def use_native_opfs_callbacks(source):
    # A threaded WasmFS proxy already waits for emscripten_proxy_finish. Let its
    # browser Promise complete without suspending the native worker's stack.
    async_import = (
        r"(var __wasmfs_opfs_\w+ = function\(ctx[^\n]*\n(?:(?!\n};).)*?)"
        r"return Asyncify\.handleAsync\(innerFunc\);"
    )
    source, async_count = re.subn(async_import, r"""\1if (ENVIRONMENT_IS_PTHREAD && ctx) {
    innerFunc().catch(error => console.error("Project storage failed", error));
    return;
  }
  return Asyncify.handleAsync(innerFunc);""", source, flags=re.DOTALL)
    # Read and write on a SyncAccessHandle return their byte counts immediately.
    sync_import = (
        r"(var __wasmfs_opfs_(?:read|write)_access = function\([^\n]+\n(?:(?!\n};).)*?)"
        r"return Asyncify\.handleAsync\(innerFunc\);"
    )
    source, sync_count = re.subn(
        sync_import, r"\1return ENVIRONMENT_IS_PTHREAD ? innerFunc() : Asyncify.handleAsync(innerFunc);",
        source, flags=re.DOTALL,
    )
    if async_count == 0 or sync_count != 2:
        raise ValueError("The pinned .NET project storage bindings changed")
    return source


def verify_editor_data(source, archive, framework):
    """Validate the single preload package manifest and stage dotnet.native.data."""
    package_calls = list(re.finditer(r"^  loadPackage\(", source, re.MULTILINE))
    if len(package_calls) != 1:
        raise ValueError(f"Expected one .NET editor preload package, found {len(package_calls)}")
    start = package_calls[0].end()
    metadata, length = json.JSONDecoder().raw_decode(source[start:])
    end = start + length
    if not source.startswith(");", end) or metadata["remote_package_size"] != archive.stat().st_size:
        raise ValueError("The .NET preload manifest does not match the data file")
    if not metadata.get("files"):
        raise ValueError("The .NET editor preload is incomplete")
    shutil.copyfile(archive, framework / "dotnet.native.data")
    return source


def stage_shader_programs(material_cache, destination):
    """Stage each cooked <key>/program.shaderpkg as <destination>/<key>.shaderpkg."""
    destination.mkdir(parents=True, exist_ok=True)
    expected = set()
    for program in sorted(material_cache.glob("*/program.shaderpkg")):
        name = program.parent.name + ".shaderpkg"
        expected.add(name)
        target = destination / name
        if (not target.is_file() or target.stat().st_size != program.stat().st_size
                or target.stat().st_mtime_ns < program.stat().st_mtime_ns):
            shutil.copyfile(program, target)
    if not expected:
        raise ValueError(f"No cooked shader programs found under {material_cache}")
    for existing in destination.glob("*.shaderpkg"):
        if existing.name not in expected:
            existing.unlink()


EAGER_ASSEMBLIES = frozenset({
    "Lucia.Web.Editor.wasm",
    "System.Runtime.wasm",
    # The first call to Program.LoadCompilerAssembly itself needs both assemblies.
    "System.Runtime.Loader.wasm",
    "System.Runtime.InteropServices.wasm",
    "System.Linq.wasm",
})


def defer_script_compiler(boot):
    """Move assemblies unused at editor startup out of the boot download."""
    start = boot.index("/*json-start*/") + len("/*json-start*/")
    end = boot.index("/*json-end*/", start)
    config = json.loads(boot[start:end])
    resources = config["resources"]
    script_assemblies = (
        "Microsoft.CodeAnalysis.wasm",
        "Microsoft.CodeAnalysis.CSharp.wasm",
        "EntitySystemGenerator.wasm",
        "GameEngine.Scripting.Web.wasm",
    )
    eager = resources["assembly"]
    by_name = {asset["virtualPath"]: asset for asset in eager}
    missing = [name for name in script_assemblies if name not in by_name]
    if missing:
        raise ValueError("The .NET boot configuration is missing a browser script compiler assembly")
    script_set = set(script_assemblies)
    resources["assembly"] = [asset for asset in eager if asset["virtualPath"] in EAGER_ASSEMBLIES]
    deferred_bcl = [
        asset for asset in eager
        if asset["virtualPath"] not in EAGER_ASSEMBLIES and asset["virtualPath"] not in script_set
    ]
    config["luciaScriptCompiler"] = deferred_bcl + [by_name[name] for name in script_assemblies]
    return boot[:start] + json.dumps(config, indent=2) + boot[end:]


def defer_editor_mailbox(source):
    # Asyncify has only one continuation per thread. Defer mailbox entry until
    # the native editor's suspended frame or startup call returns.
    source = replace_once(source, "var checkMailbox = () => {", """var checkMailbox = () => {
  if (Asyncify.state !== 0 || Asyncify.currData || Asyncify.exportCallStack.length) {
    if (Asyncify.webKitStack) Asyncify.geMailboxPending = true;
    else setTimeout(checkMailbox, 0);
    return;
  }""")
    # Background tabs can throttle a zero-delay timer for seconds. A single
    # check drains the mailbox. Schedule it once the outer export has returned,
    # without spinning on a suspended frame while a file dialog is open.
    return replace_once(source, "Asyncify.maybeStopUnwind();", """Asyncify.maybeStopUnwind();
          if (Asyncify.geMailboxPending && !Asyncify.currData && !Asyncify.exportCallStack.length && Asyncify.state === 0) {
            Asyncify.geMailboxPending = false;
            queueMicrotask(checkMailbox);
          }""")


def configure_webkit_asyncify(source):
    # WebKit can deliver the first thread command while the managed worker
    # is still installing its message handler. A checked-out worker owns one
    # thread until it returns to the pool. Post that job on the load reply.
    source = replace_once(source, "  worker.postMessage(msg, threadParams.transferList);", """  if (Asyncify.webKitStack && !worker.geLoaded)
    worker.gePendingThread = [msg, threadParams.transferList];
  else
    worker.postMessage(msg, threadParams.transferList);""")
    source = replace_once(source, "        onFinishedLoading(worker);", """        worker.geLoaded = true;
        onFinishedLoading(worker);
        if (worker.gePendingThread) {
          worker.postMessage(...worker.gePendingThread);
          delete worker.gePendingThread;
        }""")
    # A suspension can start in a contended allocator wait. Reserve the stack
    # before editor startup so that suspending that wait never calls malloc.
    source = replace_once(source, "    var ptr = _malloc(12 + Asyncify.StackSize);",
                          "    var ptr = Asyncify.webKitStack || _malloc(12 + Asyncify.StackSize);")
    source = replace_once(source, "      _free(Asyncify.currData);",
                          "      if (Asyncify.currData !== Asyncify.webKitStack) _free(Asyncify.currData);")
    source = replace_once(source, "var getCFunc = ident => {", """const webKitEditorInput = [];
function webKitEditorIsSuspended() {
  return Asyncify.state !== 0 || Asyncify.currData || Asyncify.exportCallStack.length;
}
function dispatchWebKitEditorInput(callback) {
  if (!webKitEditorIsSuspended() && !webKitEditorInput.length) callback();
  else webKitEditorInput.push(callback);
}
if (!ENVIRONMENT_IS_PTHREAD) {
  globalThis.geInstallEditorInput = () => {
    if (globalThis.navigator?.vendor === 'Apple Computer, Inc.') {
      Asyncify.webKitStack = _malloc(12 + Asyncify.StackSize);
      if (!Asyncify.webKitStack) throw new Error('Could not allocate the Web Editor startup stack.');
    }
    // A file dialog can suspend a frame in every browser. Do not enter the
    // suspended Wasm stack from another event until the dialog has returned.
    for (const name of [
        'onKeydown', 'onKeyPress', 'onKeyup', 'onBlur', 'onMousemove',
        'onMouseButtonDown', 'onMouseButtonUp', 'onMouseWheel', 'onMouseenter', 'onMouseleave',
        'onGamepadConnected', 'onGamepadDisconnected', 'onCanvasResize', 'onDevicePixelRatioChange', 'onDrop',
    ]) {
      const handler = GLFW[name];
      GLFW[name] = function(...args) {
        if (!webKitEditorIsSuspended() && !webKitEditorInput.length) return handler.apply(this, args);
        const event = args[0];
        // A printable keydown must keep its default action to produce keypress.
        if (name !== 'onKeydown' || event?.key === 'Backspace' || event?.key === 'Tab')
          event?.preventDefault?.();
        if (name === 'onDrop' && args[0]?.dataTransfer) {
          const data = args[0].dataTransfer;
          const files = Array.from(data.files);
          const items = Array.from(data.items, item => {
            const entry = item.webkitGetAsEntry?.();
            return { webkitGetAsEntry: () => entry };
          });
          args[0] = {dataTransfer: {files, items}, preventDefault() {}};
        }
        dispatchWebKitEditorInput(() => handler.apply(this, args));
      };
    }
  };
  globalThis.geDispatchWebKitEditorInput = dispatchWebKitEditorInput;
  globalThis.geDeliverWebKitInput = () => {
    if (webKitEditorIsSuspended()) return;
    for (const callback of webKitEditorInput.splice(0)) callback();
  };
}
var getCFunc = ident => {""")
    # FileReader and directory enumeration complete independently of the drop event.
    source = replace_once(source, "      reader.onloadend = e => {\n        if (reader.readyState != 2)",
                          "      reader.onloadend = e => dispatchWebKitEditorInput(() => {\n        if (reader.readyState != 2)")
    source = replace_once(source, "      };\n      reader.readAsArrayBuffer(file);",
                          "      });\n      reader.readAsArrayBuffer(file);")
    source = replace_once(source, "          entry.file(f => {",
                          "          entry.file(f => dispatchWebKitEditorInput(() => {")
    source = replace_once(source, "            markDone(fp, false);\n          });",
                          "            markDone(fp, false);\n          }));")
    source = replace_once(source, "          var rRead = function(dirEntries) {",
                          "          var rRead = dirEntries => dispatchWebKitEditorInput(() => {")
    source = replace_once(source, "            reader.readEntries(rRead);\n          };",
                          "            reader.readEntries(rRead);\n          });")
    # A nested timer delays every poll. Creating two new ports on every
    # poll can starve the storage reply. Asyncify has one pending wait per
    # thread, so the editor can reuse one channel across all of its yields.
    source = replace_once(source, "  let innerFunc = () => new Promise(resolve => setTimeout(resolve, ms));",
                          """  if (ms === 0 && Asyncify.webKitStack) {
    return Asyncify.handleAsync(() => new Promise(resolve => {
      const channel = Asyncify.webKitChannel ??= new MessageChannel();
      channel.port1.onmessage = () => {
        channel.port1.onmessage = null;
        resolve();
      };
      channel.port2.postMessage(null);
    }));
  }
  let innerFunc = () => new Promise(resolve => setTimeout(resolve, ms));""")
    # Keep the audio callback out of the suspended editor's WASM stack.
    processor = "\n    device.scriptNode.onaudioprocess = function(e) {\n"
    return replace_once(source, processor, processor + """      if (webKitEditorIsSuspended()) {
        for (let channel = 0; channel < e.outputBuffer.numberOfChannels; ++channel)
          e.outputBuffer.getChannelData(channel).fill(0);
        return;
      }
""")


def preserve_mono_exports(source, start, tick):
    # Leave Mono exports as actual Wasm functions because Mono puts them into its table.
    return replace_once(
        source,
        'for (let [x, original] of Object.entries(exports)) {\n'
        '      if (typeof original == "function") {\n        var wrapper = Asyncify.instrumentFunction(original);',
        'for (let [x, original] of Object.entries(exports)) {\n'
        f'      if (x === "{start}" || x === "{tick}" || '
        'x === "_emscripten_check_mailbox" || x === "emscripten_proxy_execute_queue") {\n'
        '        var wrapper = Asyncify.instrumentFunction(original);',
    )


def patch_glue(framework, archive):
    loader = framework / "dotnet.js"
    boot = loader.read_text()
    native, = (path for path in framework.glob("dotnet.native.*.js") if path.name in boot)
    source = native.read_text()
    patched = verify_editor_data(source, archive, framework)
    patched = preserve_mono_exports(patched, "GeStartEditor", "GeTickEditor")
    # The SDK replaces Module fields during runtime setup. Resolve against the native module
    # URL and retain the download locally until Emscripten installs it into WasmFS.
    start = patched.index("    async function fetchRemotePackage(")
    end = patched.index("    var fetchPromise;", start)
    patched = patched[:start] + """    async function fetchRemotePackage(packageName) {
      const response = await globalThis.fetch(new URL(packageName, import.meta.url));
      if (!response.ok) throw new Error(`Editor data request failed: ${response.status}`);
      return await response.arrayBuffer();
    }
""" + patched[end:]
    # Fetch outside the frame, then publish into WasmFS before GeStartEditor runs.
    patched = replace_once(patched, "async function runWithFS(Module) {",
                           "async function prepareWithFS(Module) {")
    first_directory = patched.index('      Module["FS_createPath"](')
    process_signature = "      async function processPackageData(arrayBuffer) {\n"
    process = patched.index(process_signature, first_directory)
    directories = patched[first_directory:process]
    patched = (
        patched[:first_directory]
        + "      function processPackageData(arrayBuffer) {\n"
        + "".join("  " + line for line in directories.splitlines(keepends=True))
        + patched[process + len(process_signature):]
    )
    patched = replace_once(patched, """      if (!fetched) {
        fetched = await fetchPromise;
      }
      await processPackageData(fetched);""", """      const bytes = fetched ?? await (fetchPromise ?? fetchRemotePackage(REMOTE_PACKAGE_NAME));
      fetched = undefined;
      fetchPromise = undefined;
      if (bytes.byteLength !== REMOTE_PACKAGE_SIZE) {
        throw new Error("Editor data size does not match this build.");
      }
      return () => processPackageData(bytes);""")
    # Mono installs preRun itself. Install only with the final runtime Module.
    start = patched.index("    // Detect whether the module JS file has already been loaded.")
    end = patched.index("\n  }\n  loadPackage", start)
    patched = patched[:start] + """    globalThis.geInstallEditorAssets = async activeModule => (await prepareWithFS(activeModule))();""" + patched[end:]
    patched, count = re.subn(
        r'(?m)^\s*Module\["(?:add|remove)RunDependency"\]\("datafile_[^\n]+\n', "\n", patched
    )
    if count != 2:
        raise ValueError("The pinned .NET editor data loader changed")
    # Emscripten's worker URL is emitted before the SDK fingerprints this module.
    patched = replace_once(patched, 'new URL("dotnet.native.js", import.meta.url)', 'new URL(import.meta.url)')
    patched = defer_editor_mailbox(patched)
    patched = replace_once(patched, "      _emscripten_proxy_execute_queue(queue);", """
      if (Asyncify.state === 0 && !Asyncify.currData && !Asyncify.exportCallStack.length)
        _emscripten_proxy_execute_queue(queue);""".lstrip("\n"))
    patched = configure_webkit_asyncify(use_native_opfs_callbacks(patched))
    native.write_text(patched)

    # Some SDK versions attach a digest to the native JS resource.
    def digest(value):
        return base64.b64encode(hashlib.sha256(value.encode()).digest()).decode()

    boot = boot.replace(digest(source), digest(patched))

    # The SDK sets info.isLoaded after a worker finishes loading. Its pool
    # selector reads worker.loaded and can strand native jobs on a new worker.
    runtime, = (path for path in framework.glob("dotnet.runtime.*.js") if path.name in boot)
    source = runtime.read_text()
    patched = replace_once(
        source,
        "if(n.loaded)return e.unusedWorkers.splice(t,1),n",
        "if(n.info.isLoaded)return e.unusedWorkers.splice(t,1),n",
    )
    runtime.write_text(patched)
    boot = boot.replace(digest(source), digest(patched))
    write_file(loader, defer_script_compiler(boot))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--keep-symbols", action="store_true")
    parser.add_argument("--stage-shader-programs", nargs=2, type=Path, metavar=("CACHE", "DEST"))
    parser.add_argument("--dotnet")
    parser.add_argument("--project", type=Path)
    parser.add_argument("--shaderpkg-dir", type=Path)
    parser.add_argument("--material-cache", type=Path)
    parser.add_argument("link", nargs=argparse.REMAINDER)
    config = parser.parse_args()
    if config.stage_shader_programs is not None:
        stage_shader_programs(config.stage_shader_programs[0], config.stage_shader_programs[1])
        return
    if not (config.dotnet and config.project and config.shaderpkg_dir and config.material_cache):
        parser.error("expected --dotnet, --project, --shaderpkg-dir, and --material-cache")
    if len(config.link) < 2 or config.link[0] != "--":
        parser.error("expected '-- em++ ...' after launcher options")

    arguments = []
    for arg in config.link[2:]:
        if arg.startswith("@"):
            arguments.extend(shlex.split(Path(arg[1:]).read_text()))
        else:
            arguments.append(arg)
    output, shell, objects, options = editor_inputs(arguments)
    build = Path.cwd() / "WebEditorManaged"
    build.mkdir(exist_ok=True)
    project = config.project.resolve()
    from builtin_shader_cook import FindShaderReflect, StripShaderPkgSpirv

    # The web backend only needs the WGSL of a cooked material stage.
    reflector = FindShaderReflect(config.shaderpkg_dir)
    StripShaderPkgSpirv(reflector, sorted(config.material_cache.rglob("*.shaderpkg")))
    objects.append(compiler_libcxx(config.link[1]))
    references = write_link_inputs(build, objects, options)
    publish = build / "publish"
    subprocess.run(
        [
            config.dotnet, "publish", str(project), "-c", "Release", "--output", str(publish),
            "-p:LuciaEditorNativeReferences=" + str(references),
            "-p:ArtifactsPath=" + str(build / "artifacts"),
            "-p:WasmCachePath=" + str((build / "emscripten-cache").resolve()),
            "-p:WasmRunWasmOpt=" + ("false" if config.keep_symbols else "true"),
        ],
        check=True,
    )

    stage_editor(build, output, shell, project, config.material_cache)


def preload_tags(framework):
    """Return HTML preload links for the critical boot module and binary payloads."""
    boot_text = (framework / "dotnet.js").read_text()
    start = boot_text.index("/*json-start*/") + len("/*json-start*/")
    end = boot_text.index("/*json-end*/", start)
    resources = json.loads(boot_text[start:end]).get("resources", {})
    tags = [
        '<link rel="modulepreload" href="WebEditorManaged.mjs">',
        '<link rel="modulepreload" href="_framework/dotnet.js">',
    ]
    for key in ("jsModuleRuntime", "jsModuleNative"):
        for entry in resources.get(key, []):
            tags.append(f'<link rel="modulepreload" href="_framework/{entry["name"]}">')
    for entry in resources.get("wasmNative", []):
        tags.append(f'<link rel="preload" href="_framework/{entry["name"]}" as="fetch" crossorigin="anonymous">')
    if (framework / "dotnet.native.data").is_file():
        tags.append('<link rel="preload" href="_framework/dotnet.native.data" as="fetch" crossorigin="anonymous">')
    return "\n".join(tags)


def stage_framework(publish, dest):
    """Select the current runtime from an incremental SDK publish."""
    boot = (publish / "dotnet.js").read_text()
    start = boot.index("/*json-start*/") + len("/*json-start*/")
    resources = json.loads(boot[start:boot.index("/*json-end*/", start)])["resources"]
    files = {Path("dotnet.js")}
    for kind, entries in resources.items():
        if isinstance(entries, list):
            files.update(Path(entry["name"]) for entry in entries)
        elif kind == "satelliteResources":
            for language, translations in entries.items():
                files.update(Path(language) / entry["name"] for entry in translations)
    for path in files:
        if path.is_absolute() or ".." in path.parts or not (publish / path).is_file():
            raise ValueError(f"Missing or invalid web editor resource {path}")
    for path in files:
        (dest / path).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(publish / path, dest / path)
    # The SDK fingerprints its outputs and leaves older builds side by side.
    # Limit pruning to generated framework files. Shaders are staged separately.
    for path in dest.rglob("*"):
        relative = path.relative_to(dest)
        if relative.parts[0] == "shader-programs" or relative in files:
            continue
        if path.suffix in (".wasm", ".js", ".pdb", ".dat") and path.is_file():
            path.unlink()


def stage_editor(build, output, shell, project, material_cache):
    # Leave the SDK publish output intact. Incremental publish can reuse its
    # fingerprinted loader and runtime without copying them again.
    framework = build / "publish" / "wwwroot" / "_framework"
    staged_framework = output.parent / "_framework"
    stage_framework(framework, staged_framework)
    native_packages = sorted((build / "artifacts" / "obj").glob("**/for-publish/dotnet.native.data"))
    if len(native_packages) != 1:
        raise ValueError("Expected one .NET native editor data package")
    patch_glue(staged_framework, native_packages[0])
    stage_shader_programs(material_cache, staged_framework / "shader-programs")
    shutil.copy2(project.with_name("main.mjs"), output.with_name("WebEditorManaged.mjs"))
    html = replace_once(shell.read_text(), "</head>", preload_tags(staged_framework) + "\n</head>")
    html = replace_once(html, "{{{ SCRIPT }}}",
                        '<script type="module" src="WebEditorManaged.mjs"></script>')
    output.write_text(html)


if __name__ == "__main__":
    main()
