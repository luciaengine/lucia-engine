"""Verify the managed editor's deferred assets."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import link_managed_editor as linker


class EditorPreloadTests(unittest.TestCase):
    def test_verify_editor_data_stages_single_archive(self):
        metadata = {
            "files": [
                {"filename": "/Assets/UI/a.css", "start": 0, "end": 3},
                {"filename": "/.Cache/Shaders/program-index.bin", "start": 3, "end": 6},
                {"filename": "/SeedProject/WebSmoke/test", "start": 6, "end": 9},
            ],
            "remote_package_size": 9,
        }
        source = f"  loadPackage({json.dumps(metadata)});\n}}"
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            archive = directory / "sdk.data"
            archive.write_bytes(b"CSSIDXTOP")
            self.assertEqual(linker.verify_editor_data(source, archive, directory), source)
            self.assertEqual((directory / "dotnet.native.data").read_bytes(), b"CSSIDXTOP")

    def test_stage_shader_programs_copies_and_prunes(self):
        with tempfile.TemporaryDirectory() as temp:
            cache = Path(temp) / "cache"
            dest = Path(temp) / "dest"
            (cache / "aaaa").mkdir(parents=True)
            (cache / "aaaa/program.shaderpkg").write_bytes(b"pkgA")
            dest.mkdir()
            (dest / "stale.shaderpkg").write_bytes(b"old")
            linker.stage_shader_programs(cache, dest)
            self.assertEqual((dest / "aaaa.shaderpkg").read_bytes(), b"pkgA")
            self.assertFalse((dest / "stale.shaderpkg").exists())

    def test_refuses_split_or_mismatched_archive(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            archive = directory / "sdk.data"
            archive.write_bytes(b"wrong")
            with self.assertRaisesRegex(ValueError, "does not match the data file"):
                linker.verify_editor_data(
                    '  loadPackage({"files":[{"filename":"/a","start":0,"end":1}],"remote_package_size":1});',
                    archive, directory)
            self.assertFalse((directory / "dotnet.native.data").exists())
            with self.assertRaisesRegex(ValueError, "Expected one .NET editor preload package"):
                linker.verify_editor_data("  loadPackage({});\n  loadPackage({});", archive, directory)

    def test_defer_preserves_browser_script_assembly_names_and_hashes(self):
        compiler = [
            {"virtualPath": name + ".wasm", "name": name + ".fingerprint.wasm", "hash": "sha256-test"}
            for name in ("Microsoft.CodeAnalysis", "Microsoft.CodeAnalysis.CSharp",
                         "EntitySystemGenerator", "GameEngine.Scripting.Web")
        ]
        host = {"virtualPath": "Lucia.Web.Editor.wasm", "name": "Lucia.Web.Editor.host.wasm"}
        runtime = {"virtualPath": "System.Runtime.wasm", "name": "System.Runtime.fp.wasm"}
        deferred_bcl = {"virtualPath": "System.Xml.wasm", "name": "System.Xml.fp.wasm"}
        other = {"virtualPath": "Other.wasm", "name": "Other.fingerprint.wasm"}
        resources = {
            "assembly": [host, runtime, deferred_bcl, *reversed(compiler)],
            "lazyAssembly": [other],
            "hash": "sha256-resources",
        }
        config = json.dumps({"resources": resources})
        prefix, suffix = "configure(/*json-start*/", "/*json-end*/);"
        rewritten = linker.defer_script_compiler(prefix + config + suffix)
        self.assertTrue(rewritten.startswith(prefix))
        self.assertTrue(rewritten.endswith(suffix))
        self.assertEqual(json.loads(rewritten[len(prefix):-len(suffix)]), {
            "resources": {"assembly": [host, runtime], "lazyAssembly": [other], "hash": "sha256-resources"},
            "luciaScriptCompiler": [deferred_bcl, *compiler],
        })

    def test_preload_tags_include_boot_modules_wasm_and_data(self):
        boot = {
            "resources": {
                "jsModuleRuntime": [{"name": "dotnet.runtime.rt1.js"}],
                "jsModuleNative": [{"name": "dotnet.native.nv1.js"}],
                "wasmNative": [{"name": "dotnet.native.nv1.wasm"}],
            }
        }
        with tempfile.TemporaryDirectory() as temp:
            framework = Path(temp)
            (framework / "dotnet.js").write_text(f"/*json-start*/{json.dumps(boot)}/*json-end*/")
            (framework / "dotnet.native.data").write_bytes(b"pkg")
            tags = linker.preload_tags(framework)
        self.assertEqual(tags.splitlines(), [
            '<link rel="modulepreload" href="WebEditorManaged.mjs">',
            '<link rel="modulepreload" href="_framework/dotnet.js">',
            '<link rel="modulepreload" href="_framework/dotnet.runtime.rt1.js">',
            '<link rel="modulepreload" href="_framework/dotnet.native.nv1.js">',
            '<link rel="preload" href="_framework/dotnet.native.nv1.wasm" as="fetch" crossorigin="anonymous">',
            '<link rel="preload" href="_framework/dotnet.native.data" as="fetch" crossorigin="anonymous">',
        ])

    def test_defer_refuses_an_incomplete_browser_script_compiler(self):
        with self.assertRaisesRegex(ValueError, "missing a browser script compiler assembly"):
            linker.defer_script_compiler('/*json-start*/{"resources":{"assembly":[]}}/*json-end*/')


@unittest.skipUnless(shutil.which("node"), "Node is required to exercise the emitted runtime")
class EditorInputTests(unittest.TestCase):
    def patched_runtime(self):
        sdk = """    var ptr = _malloc(12 + Asyncify.StackSize);
      _free(Asyncify.currData);
var getCFunc = ident => {
      reader.onloadend = e => {
        if (reader.readyState != 2)
      };
      reader.readAsArrayBuffer(file);
          entry.file(f => {
            markDone(fp, false);
          });
          var rRead = function(dirEntries) {
            reader.readEntries(rRead);
          };
var _emscripten_sleep = function(ms) {
  let innerFunc = () => new Promise(resolve => setTimeout(resolve, ms));
  return Asyncify.handleAsync(innerFunc);
};
_emscripten_sleep.isAsync = true;
    device.scriptNode.onaudioprocess = function(e) {
"""
        return linker.configure_webkit_asyncify(sdk)

    def test_webkit_storage_yields_without_a_nested_timer(self):
        patched = self.patched_runtime()
        sleep = patched[patched.index("var _emscripten_sleep = "):patched.index("_emscripten_sleep.isAsync")]
        script = """
const assert = require("node:assert/strict");
const timers = [];
const Asyncify = { webKitStack: 1, handleAsync: callback => callback() };
globalThis.setTimeout = (resolve, ms) => { timers.push(ms); resolve(); };
""" + sleep + """
(async () => {
    await _emscripten_sleep(0);
    assert.deepEqual(timers, []);
    await _emscripten_sleep(15);
    Asyncify.webKitStack = 0;
    await _emscripten_sleep(0);
    assert.deepEqual(timers, [15, 0]);
})().catch(error => { console.error(error); process.exitCode = 1; });
"""
        result = subprocess.run(["node"], input=script, text=True, capture_output=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_browser_typing_and_clipboard_need_no_permissions(self):
        patched = self.patched_runtime()
        handlers = patched.split("const webKitEditorInput = [];", 1)[1]
        handlers = "const webKitEditorInput = [];" + handlers.split("var getCFunc", 1)[0]
        platform = Path(__file__).resolve().parents[2] / "Engine/Modules/Platform/Source"
        window = (platform / "Window.cpp").read_text()
        init = window.split("bool Window::Initialize()", 1)[1]
        self.assertLess(init.index("GeWebInstallPasteHandler("), init.index("glfwInit()"))
        install = window.split("GeWebInstallPasteHandler, (int primaryModifier), {", 1)[1].split("\n});", 1)[0]
        clipboard = (platform / "Clipboard/Clipboard_Web.cpp").read_text()
        read = clipboard.split("GeWebClipboardRead, (), {", 1)[1].split("\n});", 1)[0]
        write = clipboard.split("GeWebClipboardWrite, (const char* utf8), {", 1)[1].split("\n});", 1)[0]
        script = """
const assert = require("node:assert/strict");
const seen = [];
const timers = [];
const listeners = new Map();
const copyListeners = new Map();
let copied;
let permissionApiAccesses = 0;
let systemCopyAllowed = true;
Object.defineProperty(globalThis, "navigator", {configurable: true, value: {
    vendor: "Apple Computer, Inc.",
    platform: "MacIntel",
    get clipboard() { ++permissionApiAccesses; throw new Error("Clipboard permission API used"); },
}});
const document = {
    addEventListener: (name, handler) => copyListeners.set(name, handler),
    removeEventListener: name => copyListeners.delete(name),
    execCommand(name) {
        assert.equal(name, "copy");
        if (!systemCopyAllowed) throw new Error("System copy blocked");
        const event = makeEvent("", {
            clipboardData: {setData(type, text) { assert.equal(type, "text/plain"); copied = text; }},
        });
        copyListeners.get(name)(event);
        assert.equal(event.defaultPrevented, true);
    },
};
const ENVIRONMENT_IS_PTHREAD = false;
const Asyncify = {state: 0, currData: null, exportCallStack: [], StackSize: 32};
const GLFW = {
    active: {keyFunc: 1, id: 2},
    onKeydown: event => seen.push(["key", event.key]),
    onKeyPress: event => seen.push(["text", event.key]),
};
const _malloc = () => 8;
globalThis.addEventListener = (name, handler) => {
    if (!listeners.has(name)) listeners.set(name, []);
    listeners.get(name).push(handler);
};
function dispatch(name, event) {
    for (const listener of listeners.get(name)) {
        listener(event);
        if (event.stopped) break;
    }
}
globalThis.setTimeout = handler => timers.push(handler);
const getWasmTableEntry = _fn => (_window, key, _scan, action, modifiers) =>
    seen.push(["paste", readClipboard(), key, action, modifiers]);
const UTF8ToString = text => text;
const stringToNewUTF8 = text => text;
function makeEvent(key, properties = {}) {
    return {
        key, ...properties, defaultPrevented: false, stopped: false,
        preventDefault() { this.defaultPrevented = true; },
        stopImmediatePropagation() { this.stopped = true; },
    };
}
""" + handlers + "\nfunction readClipboard() {" + read + "}\nfunction writeClipboard(utf8) {" + write + "}\n"
        script += "\nfunction installBrowserPaste(primaryModifier) {" + install + "}\n" + """
geInstallEditorInput();
installBrowserPaste(8);
addEventListener("keydown", event => GLFW.onKeydown(event));
const down = makeEvent("a");
Asyncify.state = 1;
GLFW.onKeydown(down);
if (!down.defaultPrevented) GLFW.onKeyPress(makeEvent("a"));
Asyncify.state = 0;
geDeliverWebKitInput();
assert.deepEqual(seen, [["key", "a"], ["text", "a"]]);

writeClipboard("Lucia clipboard");
assert.equal(copied, "Lucia clipboard");
assert.equal(copyListeners.size, 0);
systemCopyAllowed = false;
writeClipboard("Tab copy");
assert.equal(readClipboard(), "Tab copy");
assert.equal(copyListeners.size, 0);

const key = makeEvent("v", {code: "KeyV", metaKey: true});
dispatch("keydown", key);
assert.equal(key.defaultPrevented, false);
assert.equal(key.stopped, true);
const paste = makeEvent("", {
    clipboardData: {types: ["text/plain"], getData: () => "External paste"},
});
dispatch("paste", paste);
assert.equal(paste.defaultPrevented, true);
timers.shift()();
assert.deepEqual(seen.slice(2), [["paste", "External paste", 86, 1, 8]]);
assert.equal(readClipboard(), "Tab copy");


delete globalThis.geDispatchWebKitEditorInput;
dispatch("keydown", makeEvent("v", {code: "KeyV", ctrlKey: true}));
timers.shift()();
assert.deepEqual(seen.at(-1), ["paste", "Tab copy", 86, 1, 2]);
dispatch("paste", paste);
assert.deepEqual(seen.slice(2), [
    ["paste", "External paste", 86, 1, 8],
    ["paste", "Tab copy", 86, 1, 2],
    ["paste", "External paste", 86, 1, 8],
]);
dispatch("keydown", makeEvent("v", {code: "KeyV", ctrlKey: true}));
GLFW.active = {keyFunc: 3, id: 4};
timers.shift()();
assert.equal(seen.length, 5);
assert.equal(permissionApiAccesses, 0);
"""
        result = subprocess.run(["node"], input=script, text=True, capture_output=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
