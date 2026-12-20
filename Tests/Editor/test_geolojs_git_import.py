"""Integration with the real GeoloJS repository. Run directly with HTTPS access."""
import json
from pathlib import Path
import struct
import tempfile
import unittest

from test_three_example_import import importer


class GeoloJsGitImportTests(unittest.TestCase):
    def test_pinned_granite_boulder_in_both_modes(self):
        revision = "d38f4ffe668a8fba8365d0889eda968bedc059d1"
        url = "https://github.com/maxliebscher/GeoloJS"
        for mode in ("native", "source"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                name = importer.import_repository(root, f"{url}#{revision}", mode)
                package = root / "Packages" / name
                manifest = json.loads((package / "package.json").read_text())
                self.assertEqual(manifest["threeExample"], {"url": url, "commit": revision, "mode": mode})
                prefab = (package / "Assets/Package Features/Granite Boulder.prefab").read_text()
                if mode == "native":
                    record = json.loads((package / "Assets/.assetmanifest").read_text().splitlines()[1])
                    self.assertIn(record["guid"], prefab)
                    mesh = (package / "Assets" / record["path"]).read_bytes()
                    length = struct.unpack_from("<I", mesh, 12)[0]
                    gltf = json.loads(mesh[20:20 + length])
                    primitive = gltf["meshes"][0]["primitives"][0]
                    self.assertEqual(gltf["accessors"][primitive["indices"]]["count"], 960)
                    self.assertIn("NORMAL", primitive["attributes"])
                    self.assertIn("TEXCOORD_0", primitive["attributes"])
                    material = gltf["materials"][primitive["material"]]
                    pbr = material["pbrMetallicRoughness"]
                    maps = (pbr["baseColorTexture"], material["normalTexture"], pbr["metallicRoughnessTexture"])
                    self.assertEqual(len({entry["index"] for entry in maps}), 3)
                    for entry in maps:
                        image = gltf["images"][gltf["textures"][entry["index"]]["source"]]
                        self.assertGreater(gltf["bufferViews"][image["bufferView"]]["byteLength"], 0)
                else:
                    self.assertIn(f"Packages/{name}/boulder.mjs", prefab)
                    self.assertTrue((package / "Source/src/piece.js").is_file())
                    self.assertTrue((package / "Three/build/three.module.js").is_file())


if __name__ == "__main__":
    unittest.main()
