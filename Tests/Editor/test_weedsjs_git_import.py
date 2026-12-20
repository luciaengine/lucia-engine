"""Network integration case. Run this file directly with Git, Python and HTTPS access."""
import json
from pathlib import Path
import tempfile
import unittest

from test_three_example_import import importer


class WeedsJsGitImportTests(unittest.TestCase):
    def test_pinned_meadow_package_in_both_modes(self):
        revision = "61e8996336a2bcd4471cc1c79b4be88d381d1bb6"
        url = "https://github.com/maxliebscher/WeedsJS"
        for mode in ("native", "source"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as folder:
                project = Path(folder)
                name = importer.import_repository(project, f"{url}#{revision}", mode)
                self.assertEqual(name, "three-weedsjs")
                package = project / "Packages" / name
                manifest = json.loads((package / "package.json").read_text())
                self.assertEqual(manifest["threeExample"], {"url": url, "commit": revision, "mode": mode})
                prefab = (package / "Assets/Package Features/Meadow Grass.prefab").read_text()
                if mode == "native":
                    self.assertIn("TerrainGrass.enabled = true", prefab)
                else:
                    self.assertIn(f"Packages/{name}/meadow.mjs", prefab)
                    self.assertTrue((package / "Source/src/geometry.js").is_file())
                    self.assertEqual(json.loads((package / "Three/package.json").read_text())["version"], "0.187.0")


if __name__ == "__main__":
    unittest.main()
