#!/usr/bin/env python3
"""The Web Editor stage copies a complete managed build and refuses an incomplete one."""

import hashlib
import json
import sys
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import stage_web_editor as stage

kRevision = "0123456789abcdef0123456789abcdef01234567"


def WriteBuild(binDir: Path) -> None:
    framework = binDir / "_framework"
    (framework / "de").mkdir(parents=True)
    (framework / stage.kProgramFolder).mkdir(parents=True)
    boot = {"resources": {
        "jsModuleNative": [{"name": "dotnet.native.abc.js"}],
        "wasmNative": [{"name": "dotnet.native.abc.wasm"}],
        "assembly": [{"virtualPath": "App.wasm", "name": "App.abc.wasm"}],
        "satelliteResources": {"de": [{"virtualPath": "App.resources.wasm", "name": "App.resources.abc.wasm"}]}},
        "luciaScriptCompiler": [{"virtualPath": "Compiler.wasm", "name": "Compiler.abc.wasm"}]}
    (framework / "dotnet.js").write_text(f"/*json-start*/{json.dumps(boot)}/*json-end*/")
    startup = {"files": [{"filename": "/Assets/Shaders/sky.shaderpkg", "start": 0, "end": 3},
                         {"filename": stage.kVariantIndex, "start": 3, "end": 5}],
               "remote_package_size": 5}
    (framework / "dotnet.native.abc.js").write_text(f"  loadPackage({json.dumps(startup)});\n")
    (framework / stage.kStartupPackage).write_bytes(b"pkgix")
    (framework / stage.kProgramFolder / "abcd.shaderpkg").write_bytes(b"prog")
    for name in ("dotnet.native.abc.wasm", "App.abc.wasm", "de/App.resources.abc.wasm", "Compiler.abc.wasm"):
        (framework / name).write_bytes(b"\0asm")
    (binDir / stage.kPage).write_text(
        f'<head><link rel="modulepreload" href="{stage.kModule}">'
        '<link rel="preload" href="_framework/dotnet.native.abc.wasm" as="fetch" crossorigin="anonymous">'
        f'</head><body><script type="module" src="{stage.kModule}"></script></body>'
    )
    (binDir / stage.kModule).write_text("import './_framework/dotnet.js';")
    (binDir / stage.kLogo).write_bytes(b"RIFF")
    (binDir / stage.kNotices).write_text("notices")


class StageWebEditorTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.binDir = Path(temporary.name) / "bin"
        self.out = Path(temporary.name) / "site"
        WriteBuild(self.binDir)

    def test_complete_build_stages_under_a_content_hashed_folder(self):
        managed = stage.Stage(self.binDir, self.out, kRevision)
        self.assertRegex(managed, r"^managed-[0-9a-f]{12}$")
        indexHtml = (self.out / "index.html").read_text()
        self.assertIn(f'src="{managed}/{stage.kModule}"', indexHtml)
        self.assertIn(f'href="{managed}/{stage.kModule}"', indexHtml)
        self.assertIn(f'href="{managed}/_framework/dotnet.native.abc.wasm"', indexHtml)
        self.assertEqual((self.out / "revision.txt").read_text(), kRevision + "\n")
        self.assertTrue((self.out / managed / "_framework/de/App.resources.abc.wasm").is_file())
        self.assertTrue((self.out / stage.kLogo).is_file())

    def test_local_recovery_module_is_required_and_fingerprinted(self):
        (self.binDir / stage.kModule).write_text("import './recovery.mjs';")
        with self.assertRaisesRegex(stage.StageError, "recovery"):
            stage.Stage(self.binDir, self.out, kRevision)
        source = self.binDir / "recovery.mjs"
        source.write_text("export const version = 1;")
        first = stage.Stage(self.binDir, self.out, kRevision)
        self.assertEqual((self.out / first / source.name).read_bytes(), source.read_bytes())
        self.assertTrue((self.out / "lucia-offline.js").is_file())
        self.assertIn('name="lucia-offline"', (self.out / "index.html").read_text())
        source.write_text("export const version = 2;")
        second = stage.Stage(self.binDir, self.out.parent / "other", kRevision)
        self.assertNotEqual(first, second)

    def test_large_file_uses_a_bounded_read_and_keeps_the_existing_hash(self):
        name = "large.wasm"
        data = b"0123456789" * 250000 + b"tail"
        file = self.binDir / name
        file.write_bytes(data)
        expected = hashlib.sha256(name.encode() + b"\0" + hashlib.sha256(data).digest())
        with patch.object(Path, "read_bytes", side_effect=AssertionError("Unbounded read")):
            self.assertEqual(stage.ContentHash([(name, file)]), expected.hexdigest()[:stage.kHashLength])

    def test_shader_batches_preserve_order_and_propagate_read_failures(self):
        files = []
        expected = hashlib.sha256()
        for i in reversed(range(67)):
            name = f"shader-{i}.shaderpkg"
            path = self.binDir / name
            path.write_bytes(bytes([i]))
            files.append((name, path))
            expected.update(name.encode() + b"\0" + hashlib.sha256(bytes([i])).digest())
        self.assertEqual(stage.ContentHash(files), expected.hexdigest()[:stage.kHashLength])
        files[37][1].unlink()
        with self.assertRaises(FileNotFoundError):
            stage.ContentHash(files)

    def test_folder_name_follows_the_content(self):
        first = stage.Stage(self.binDir, self.out / "a", kRevision)
        (self.binDir / "_framework/App.abc.wasm").write_bytes(b"\0asm changed")
        self.assertNotEqual(first, stage.Stage(self.binDir, self.out / "b", kRevision))

    def test_missing_boot_file_is_refused(self):
        (self.binDir / "_framework/de/App.resources.abc.wasm").unlink()
        with self.assertRaisesRegex(stage.StageError, "de/App.resources.abc.wasm"):
            stage.Stage(self.binDir, self.out, kRevision)

    def test_preload_size_mismatch_is_refused(self):
        (self.binDir / "_framework" / stage.kStartupPackage).write_bytes(b"short and wrong")
        with self.assertRaisesRegex(stage.StageError, "its manifest says 5"):
            stage.Stage(self.binDir, self.out, kRevision)

    def test_preload_without_variant_index_is_refused(self):
        native = self.binDir / "_framework/dotnet.native.abc.js"
        native.write_text(native.read_text().replace(stage.kVariantIndex, "/.Cache/Shaders/other.bin"))
        with self.assertRaisesRegex(stage.StageError, "material variant index"):
            stage.Stage(self.binDir, self.out, kRevision)

    def test_missing_shader_programs_folder_is_refused(self):
        (self.binDir / "_framework" / stage.kProgramFolder / "abcd.shaderpkg").unlink()
        with self.assertRaisesRegex(stage.StageError, "shader-programs"):
            stage.Stage(self.binDir, self.out, kRevision)

    def test_short_revision_is_refused(self):
        with self.assertRaisesRegex(stage.StageError, "full commit hash"):
            stage.Stage(self.binDir, self.out, kRevision[:12])


if __name__ == "__main__":
    unittest.main()
