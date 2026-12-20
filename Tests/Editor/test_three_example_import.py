import importlib.util
import json
from pathlib import Path
import tempfile
import unittest
import unittest.mock

SCRIPT = Path(__file__).resolve().parents[2] / "Apps/Editor/Assets/Tools/ThreeJs/import_example.py"
spec = importlib.util.spec_from_file_location("three_import", SCRIPT)
importer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(importer)


class ImportTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "source"
        self.source.mkdir()
        (self.source / "main.js").write_text("import * as THREE from 'three';\nnew THREE.WebGLRenderer();")
        self.output = self.root / "output"
        self.output.mkdir()

    def convert(self, mode):
        return importer.convert(self.source, self.output, "https://github.com/example/demo", "abc", mode)

    def test_native_bloom_parameters(self):
        with (self.source / "main.js").open("a") as entry:
            entry.write("\nimport { UnrealBloomPass } from 'three/addons/postprocessing/UnrealBloomPass.js';"
                        "\nnew UnrealBloomPass(new THREE.Vector2(800, 600), 0.8, 0.4, 0.7);")
        self.convert("native")
        prefab, = self.output.rglob("*.prefab")
        self.assertIn("BloomEffect.intensity = 0.8", prefab.read_text())
        self.assertIn("BloomEffect.threshold = 0.7", prefab.read_text())

    def test_unknown_native_refused(self):
        with self.assertRaises(ValueError):
            self.convert("native")
        self.assertEqual(list(self.output.iterdir()), [])

    def test_source_links_to_original_entry(self):
        with unittest.mock.patch.object(importer, "install_three") as install:
            self.convert("source")
        install.assert_called_once()
        prefab, = self.output.rglob("*.prefab")
        self.assertIn("/Source/main.js", prefab.read_text())
        self.assertEqual((self.output / "Source/main.js").read_bytes(), (self.source / "main.js").read_bytes())

    def test_inline_html_entry(self):
        (self.source / "index.html").write_text(
            '<script type="module">import * as THREE from "three"; new THREE.WebGLRenderer();</script>')
        with unittest.mock.patch.object(importer, "install_three"):
            self.convert("source")
        prefab, = self.output.rglob("*.prefab")
        self.assertIn("Source/lucia-inline-entry.mjs", prefab.read_text())
        self.assertIn("new THREE.WebGLRenderer()", (self.output / "Source/lucia-inline-entry.mjs").read_text())

    def test_water_is_an_editable_surface(self):
        (self.source / "package.json").write_text(json.dumps({"name": "wateryjs"}))
        (self.source / "src").mkdir()
        (self.source / "src/water-surface.js").write_text("export function createWaterSurface(three) {}")
        self.convert("native")
        prefab, = (self.output / "Assets/Package Features").glob("*.prefab")
        self.assertIn("OceanSurface.Enabled = true", prefab.read_text())
        self.assertFalse((self.output / "Source").exists())

    def test_weeds_geometry_export_takes_precedence_over_demo_renderers(self):
        (self.source / "package.json").write_text(json.dumps({
            "name": "weedsjs", "exports": {"./geometry": "./src/geometry.js"}}))
        (self.source / "src").mkdir()
        (self.source / "src/geometry.js").write_text("export function createStandGeometry() {}")
        (self.source / "another-demo.js").write_bytes((self.source / "main.js").read_bytes())
        self.convert("native")
        prefab = self.output / "Assets/Package Features/Meadow Grass.prefab"
        self.assertIn("Terrain.enabled = true", prefab.read_text())
        self.assertIn("TerrainGrass.enabled = true", prefab.read_text())
        self.output = self.root / "source-package"
        self.output.mkdir()
        with unittest.mock.patch.object(importer, "install_three"):
            self.convert("source")
        self.assertIn("/meadow.mjs", (self.output / "Assets/Package Features/Meadow Grass.prefab").read_text())
        self.assertIn("./Source/src/geometry.js", (self.output / "meadow.mjs").read_text())

    def test_unknown_library_refused(self):
        (self.source / "main.js").write_text("export function run() {}")
        with self.assertRaises(ValueError):
            self.convert("source")

    def test_non_https_and_ref_options_refused(self):
        for url in ["file:///tmp/test", "https://github.com/u/r#--upload-pack", "ssh://example/repo"]:
            with self.assertRaises(ValueError):
                importer.parse_url(url)


if __name__ == "__main__":
    unittest.main()
