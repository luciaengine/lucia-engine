"""Preview cook invalidation and recovery without requiring the SDK."""

import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import preview_shader_cook as preview


class PreviewShaderTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name).resolve()
        self.source = self.root / "shaders"
        self.source.mkdir()
        self.out = self.root / "out"
        self.out.mkdir()
        self.tool = self.root / "compiler"
        self.tool.write_bytes(b"version1")
        self.desktop = self.root / "cloud.shaderpkg"
        self.desktop.write_bytes(b"desktop")
        self.manifest = self.root / "cache.json"
        self.main = self.source / "cloud.comp"
        self.main.write_text('#include "shared.glsl"')
        self.other = self.source / "sky.vert"
        self.other.write_text("sky")
        self.shared = self.source / "shared.glsl"
        self.shared.write_text("blue")
        self.events = []
        self.preprocessed = []
        self.stages = {"sky": ("sky.vert", [])}
        for target, name, value in (
            (preview.cook, "kExtraShaderRoots", []),
            (preview.cook, "kSharedShaderRoots", []),
            (preview.cook, "FindToolchain", lambda: (self.tool,) * 3),
            (preview.cook, "FindShaderReflect", lambda *args: self.tool),
            (preview.shadercook, "FindTool", lambda *args: self.tool),
            (preview.shadercook, "Preprocess", self.flatten),
            (preview.cook, "CookBuiltinPackages", self.package),
            (preview.cook, "CookStageShaders", self.stage),
        ):
            mock = patch.object(target, name, value)
            mock.start()
            self.addCleanup(mock.stop)

    def flatten(self, source, kind, glslc, defines, dirs, out):
        self.preprocessed.append(source.name)
        files = [source, self.shared] if source == self.main else [source]
        out.write_text("".join(f'#line 1 "{p}"\n{p.read_text().strip()}\n' for p in files))

    def package(self, *args, **kwargs):
        self.events.append("cloud")
        (self.out / "cloud.shaderpkg").write_bytes(self.shared.read_bytes())
        return []

    def stage(self, *args, **kwargs):
        self.events.append("sky")
        (self.out / "sky.wgsl").write_bytes(self.other.read_bytes())
        return []

    def build(self, *expected):
        self.events.clear()
        self.preprocessed.clear()
        preview.CookPreview(self.root, self.source, self.out, {"cloud": {"cs": "cloud.comp"}},
                            self.stages, self.tool, self.manifest)
        self.assertCountEqual(self.events, expected)

    def test_hashes_resolved_includes_and_checks_final_artifacts(self):
        self.build("sky", "cloud")
        self.build()
        self.assertFalse(self.preprocessed)
        info = self.shared.stat()
        self.shared.write_text("pink")
        os.utime(self.shared, ns=(info.st_atime_ns, info.st_mtime_ns))
        self.build("cloud")
        self.assertNotIn("sky.vert", self.preprocessed)
        self.shared.write_text("pink\n")
        self.build()
        self.assertEqual(self.preprocessed, ["cloud.comp"])
        (self.out / "sky.wgsl").write_bytes(b"bad")
        self.build("sky")
        (self.out / "cloud.shaderpkg").unlink()
        self.build("cloud")
        self.desktop.write_bytes(b"changed")
        self.build("cloud")
        self.tool.write_bytes(b"version2")
        self.build("sky", "cloud")

    def test_inventory_shadowing_retirement_and_cache_recovery(self):
        self.build("sky", "cloud")
        (self.source / "new.glsl").write_text("new path")
        self.build("sky", "cloud")
        self.manifest.write_text("truncated")
        self.build("sky", "cloud")
        self.stages.clear()
        untouched = self.out / "unrelated.wgsl"
        untouched.write_bytes(b"unmanaged")
        self.build()
        self.assertFalse((self.out / "sky.wgsl").exists())
        self.assertTrue(untouched.exists())

    def test_failed_or_missing_sources_never_publish_a_cache_hit(self):
        self.build("sky", "cloud")
        previous = self.manifest.read_bytes()
        self.shared.write_text("invalid")
        with patch.object(preview.cook, "CookBuiltinPackages", return_value=[("cloud", "bad shader")]):
            with self.assertRaisesRegex(RuntimeError, "bad shader"):
                self.build()
        self.assertEqual(previous, self.manifest.read_bytes())
        self.build("cloud")
        self.desktop.unlink()
        with self.assertRaisesRegex(RuntimeError, "Missing desktop package"):
            self.build()
