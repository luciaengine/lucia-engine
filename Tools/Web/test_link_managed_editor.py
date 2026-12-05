"""Verify the managed editor's deferred assets."""
import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

import link_managed_editor as linker


class EditorPreloadTests(unittest.TestCase):
    def test_split_keeps_ordered_bytes_in_each_preload(self):
        metadata = {
            "files": [
                {"filename": "/.Cache/Shaders/a/program.shaderpkg", "start": 0, "end": 2},
                {"filename": "/Assets/UI/a.css", "start": 2e0, "end": 5},
                {"filename": "/.Cache/Shaders/index.bin", "start": 5, "end": 8},
                {"filename": "/SeedProject/WebSmoke/test", "start": 8, "end": 9},
            ],
            "remote_package_size": 9,
        }
        source = f"  loadPackage({json.dumps(metadata)});\n}}"
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            archive = directory / "sdk.data"
            archive.write_bytes(b"abCSSIDXZ")
            rewritten = linker.split_editor_data(source, archive, directory)
            self.assertEqual(archive.read_bytes(), b"abCSSIDXZ")
            self.assertEqual((directory / "dotnet.native.data").read_bytes(), b"CSSZ")
            self.assertEqual((directory / "dotnet.native.shaders.data").read_bytes(), b"abIDX")

        decoder = json.JSONDecoder()
        calls = rewritten.splitlines()
        startup, _ = decoder.raw_decode(calls[0].removeprefix("  loadPackage("))
        shaders, end = decoder.raw_decode(calls[1].removeprefix("  loadPackage("))
        self.assertEqual(calls[1].removeprefix("  loadPackage(")[end:], ', "dotnet.native.shaders.data");')
        self.assertEqual([(f["start"], f["end"]) for f in startup["files"]], [(0, 3), (3, 4)])
        self.assertEqual([(f["start"], f["end"]) for f in shaders["files"]], [(0, 2), (2, 5)])
        self.assertEqual(startup["remote_package_size"], 4)
        self.assertEqual(shaders["remote_package_size"], 5)

    def test_defer_preserves_browser_script_assembly_names_and_hashes(self):
        compiler = [
            {"virtualPath": name + ".wasm", "name": name + ".fingerprint.wasm", "hash": "sha256-test"}
            for name in ("Microsoft.CodeAnalysis", "Microsoft.CodeAnalysis.CSharp",
                         "EntitySystemGenerator", "GameEngine.Scripting.Web")
        ]
        host = {"virtualPath": "Lucia.Web.Editor.wasm", "name": "Lucia.Web.Editor.host.wasm"}
        other = {"virtualPath": "Other.wasm", "name": "Other.fingerprint.wasm"}
        resources = {"assembly": [host, *reversed(compiler)], "lazyAssembly": [other], "hash": "sha256-resources"}
        config = json.dumps({"resources": resources})
        prefix, suffix = "configure(/*json-start*/", "/*json-end*/);"
        rewritten = linker.defer_script_compiler(prefix + config + suffix)
        self.assertTrue(rewritten.startswith(prefix))
        self.assertTrue(rewritten.endswith(suffix))
        self.assertEqual(json.loads(rewritten[len(prefix):-len(suffix)]), {
            "resources": {"assembly": [host], "lazyAssembly": [other], "hash": "sha256-resources"},
            "luciaScriptCompiler": compiler,
        })

    def test_defer_refuses_an_incomplete_browser_script_compiler(self):
        with self.assertRaisesRegex(ValueError, "missing a browser script compiler assembly"):
            linker.defer_script_compiler('/*json-start*/{"resources":{"assembly":[]}}/*json-end*/')

    def test_refuses_wrong_archive_size(self):
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            archive = directory / "sdk.data"
            archive.write_bytes(b"wrong")
            with self.assertRaisesRegex(ValueError, "does not match the data file"):
                linker.split_editor_data(
                    '  loadPackage({"files":[],"remote_package_size":1});', archive, directory)
            self.assertEqual(list(directory.iterdir()), [archive])


@unittest.skipUnless(shutil.which("node"), "Node is required to exercise the emitted runtime")
class EditorInputTests(unittest.TestCase):
    def test_browser_typing_and_clipboard_need_no_permissions(self):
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
    device.scriptNode.onaudioprocess = function(e) {
"""
        patched = linker.configure_webkit_asyncify(sdk)
        handlers = patched.split("const webKitEditorInput = [];", 1)[1]
        handlers = "const webKitEditorInput = [];" + handlers.split("var getCFunc", 1)[0]
        clipboard = (Path(__file__).resolve().parents[2] /
                     "Engine/Modules/Platform/Source/Clipboard_Web.cpp").read_text()
        read = clipboard.split("GeWebClipboardRead, (), {", 1)[1].split("\n});", 1)[0]
        write = clipboard.split("GeWebClipboardWrite, (const char* utf8), {", 1)[1].split("\n});", 1)[0]
        script = """
const assert = require("node:assert/strict");
const seen = [];
const timers = [];
const listeners = new Map();
const copyListeners = new Map();
let copied;
let systemCopyAllowed = true;
Object.defineProperty(globalThis, "navigator", {configurable: true, value: {
    vendor: "Apple Computer, Inc.",
    get clipboard() { throw new Error("The runtime requested clipboard permissions"); },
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
globalThis.addEventListener = (name, handler) => listeners.set(name, handler);
globalThis.setTimeout = handler => timers.push(handler);
const dynCall_viiiii = (_fn, _window, key, _scan, action, modifiers) =>
    seen.push(["paste", readClipboard(), key, action, modifiers]);
const UTF8ToString = text => text;
const stringToNewUTF8 = text => text;
function makeEvent(key, properties = {}) {
    return {key, ...properties, defaultPrevented: false, preventDefault() { this.defaultPrevented = true; }};
}
""" + handlers + "\nfunction readClipboard() {" + read + "}\nfunction writeClipboard(utf8) {" + write + "}\n" + """
geInstallEditorInput();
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
GLFW.onKeydown(key);
assert.equal(key.defaultPrevented, false);
const paste = makeEvent("", {
    clipboardData: {types: ["text/plain"], getData: () => "External paste"},
});
listeners.get("paste")(paste);
assert.equal(paste.defaultPrevented, true);
timers.shift()();
assert.deepEqual(seen.slice(2), [["paste", "External paste", 86, 1, 8]]);
assert.equal(readClipboard(), "Tab copy");

GLFW.onKeydown(makeEvent("v", {code: "KeyV", ctrlKey: true}));
timers.shift()();
assert.deepEqual(seen.at(-1), ["paste", "Tab copy", 86, 1, 2]);
"""
        result = subprocess.run(["node"], input=script, text=True, capture_output=True, timeout=15)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
