import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
import unittest


class SceneSubsetCookTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name).resolve()
        self.scene = self.root/'authored.scene'
        self.scene.write_text('[scene name="Test" version=1]\n'
            '[entity id="child" parent="root"]\nName.value="Destination"\nSkyEnvironment.SunLight="sun"\n'
            '[entity id="unused"]\nName.value="Other level"\n'
            '[entity id="sun"]\nLight.intensity=2\n'
            '[entity id="root"]\nName.value="Shared parent"\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.output = self.root/'derived'
        self.selection = self.root/'roots.json'
        self.camera = self.root/'camera.json'

    def run_tool(self, roots=None, success=True, output=None, framing=None):
        command = [TOOL, '--scene', str(self.scene), '--output', str(output or self.output)]
        if roots is not None:
            self.selection.write_text(json.dumps(roots))
            command += ['--selection', str(self.selection)]
        if framing is not None:
            self.camera.write_text(json.dumps(framing))
            command += ['--framing', str(self.camera)]
        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode == 0, success, result.stdout + result.stderr)
        self.assertEqual(hashlib.sha256(self.scene.read_bytes()).hexdigest(), self.identity)
        return result

    def test_inspection_keeps_source_and_does_not_emit_replacement_scene(self):
        self.run_tool()
        catalog = json.loads((self.output/'catalog.json').read_text())
        self.assertEqual(len(catalog['entities']), 4)
        self.assertEqual(catalog['entities'][0]['dependency_ids'], ['root', 'sun'])
        self.assertFalse(catalog['semantic_dependencies_inferred'])
        self.assertFalse((self.output/'scene.scene').exists())

    def test_binary_snapshot_preserves_source_and_refuses_subset_options(self):
        command = [TOOL, '--scene', str(self.scene), '--binary-snapshot']
        result = subprocess.run(command + ['--output', str(self.output)],
                                capture_output=True, text=True, timeout=30)
        self.assertNotEqual(result.returncode, 0)
        snapshot = self.scene.with_suffix('.scene.snapshot')
        self.assertFalse(snapshot.exists())
        self.assertFalse(self.output.exists())

        result = subprocess.run(command, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(snapshot.read_bytes()[:4], b'LSCN')
        self.assertEqual(hashlib.sha256(self.scene.read_bytes()).hexdigest(), self.identity)

    def test_headless_framing_projects_cubes_and_explicit_world_bounds(self):
        self.scene.write_text(
            '[scene name="Framing" version=1]\n'
            '[entity id="front"]\nMeshRenderer.meshPrimitive=Cube\n'
            'Transform.position=(1000000000, 0, 3)\nTransform.scale=(3, 3, 1)\n'
            'Transform.rotation=(0, 0, 0, 1)\n'
            '[entity id="behind"]\nMeshRenderer.meshPrimitive=Sphere\n'
            '[entity id="child" parent="front"]\nMeshRenderer.meshPrimitive=Cube\n'
            '[entity id="hidden"]\nMeshRenderer.meshPrimitive=Cube\nMeshRenderer.enabled=false\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(framing={
            'eye': [1000000000, 0, 0],
            'target': [1000000000, 0, 1],
            'bounds': {'behind': {'min': [999999999.5, -0.5, 5], 'max': [1000000000.5, 0.5, 6]}},
        })
        report = json.loads((self.output/'framing.json').read_text())
        self.assertEqual((report['width'], report['height']), (64, 36))
        self.assertEqual([item['entityId'] for item in report['coverage']], ['front', 'behind'])
        front, behind = report['coverage']
        self.assertEqual(front['source'], 'primitiveCube')
        self.assertGreater(front['visible'], 0)
        self.assertEqual(behind['source'], 'explicitBounds')
        self.assertGreater(behind['projected'], 0)
        self.assertEqual(behind['visible'], 0)
        self.assertEqual(report['skipped'], [
            {'entityId': 'child', 'reason': 'parentedTransformNeedsExplicitBounds'},
            {'entityId': 'hidden', 'reason': 'meshHidden'},
        ])
        header = b'P6\n64 36\n255\n'
        image = (self.output/'framing.ppm').read_bytes()
        self.assertTrue(image.startswith(header))
        pixels = image[len(header):]
        self.assertEqual(len(pixels), 64*36*3)
        color = bytes(front['rgb'])
        self.assertEqual(sum(pixels[i:i+3] == color for i in range(0, len(pixels), 3)), front['visible'])
        self.assertNotIn('properties', json.loads((self.output/'catalog.json').read_text())['entities'][0])
        self.assertTrue((self.output/'complete.json').exists())

    def test_invalid_framing_leaves_no_output(self):
        camera = {'eye': [0, 0, 0], 'target': [0, 0, 1]}
        for invalid in (
            dict(camera, target=[0, 0, 0]),
            dict(camera, near=5, far=1),
            dict(camera, bounds={'absent': {'min': [0, 0, 0], 'max': [1, 1, 1]}}),
            dict(camera, bounds={'root': {'min': [1, 0, 0], 'max': [0, 1, 1]}}),
        ):
            with self.subTest(camera=invalid):
                self.run_tool(framing=invalid, success=False)
                self.assertFalse(self.output.exists())

    def test_subset_closure_and_roundtrip(self):
        self.run_tool(['child'])
        catalog = json.loads((self.output/'catalog.json').read_text())
        self.assertEqual([e['id'] for e in catalog['entities']], ['child', 'sun', 'root'])
        self.assertEqual(json.loads((self.output/'complete.json').read_text())['entities'], 3)
        self.scene = self.output/'scene.scene'
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(output=self.root/'roundtrip')
        actual = json.loads((self.root/'roundtrip/catalog.json').read_text())
        self.assertEqual(actual['entities'], catalog['entities'])

    def test_unknown_root_and_invalid_selection_fail_before_output(self):
        for roots in (['missing'], {'id': 'child'}, [False]):
            with self.subTest(roots=roots):
                self.run_tool(roots, success=False)
                self.assertFalse(self.output.exists())

    def test_empty_subset_is_explicit(self):
        self.run_tool([])
        self.assertEqual(json.loads((self.output/'catalog.json').read_text())['entities'], [])

    def test_existing_output_and_authored_directory_are_preserved(self):
        self.output.mkdir()
        sentinel = self.output/'keep'
        sentinel.write_text('keep')
        self.run_tool(['child'], success=False)
        self.run_tool(['child'], success=False, output=self.root)
        self.assertEqual(sentinel.read_text(), 'keep')
        self.assertEqual(list(self.output.iterdir()), [sentinel])

    def test_linked_destination_is_rejected(self):
        target = self.root/'owned'
        target.mkdir()
        link = self.root/'linked'
        link.symlink_to(target, target_is_directory=True)
        self.run_tool(['child'], success=False, output=link/'derived')
        self.assertFalse((target/'derived').exists())

    def test_unparseable_values_and_embeds_fail_closed(self):
        for body in ('[entity id="a"]\nFuture.Value=(broken\n',
                     '[embed id="mat" type="Material"]\nalbedo=(1,0,0)\n'):
            self.scene.write_text('[scene name="Unsupported" version=1]\n'+body)
            self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
            self.run_tool(success=False)
            self.assertFalse(self.output.exists())

    def test_batch_closes_each_group_and_preserves_input(self):
        groups = self.root/'groups.json'
        groups.write_text(json.dumps({'first': ['child'], 'second': ['unused'], 'empty': []}))
        result = subprocess.run([TOOL, '--scene', str(self.scene), '--output', str(self.output),
                                 '--groups', str(groups)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads((self.output/'complete.json').read_text())['groups']
        self.assertEqual(report['first']['entity_ids'], ['child', 'sun', 'root'])
        self.assertEqual(report['second']['entity_ids'], ['unused'])
        self.assertEqual(report['empty']['entity_ids'], [])
        self.assertEqual(hashlib.sha256(self.scene.read_bytes()).hexdigest(), self.identity)
        for record in report.values():
            self.assertEqual((self.output/record['file']).stat().st_size, record['bytes'])

    def test_invalid_batch_rejected_without_output(self):
        groups = self.root/'groups.json'
        for data in ({'ok': ['child'], 'bad': ['missing']}, {'../escape': ['child']},
                     {'CON': []}, {'nul': []}, {'a.scene': []}, {'a': False}, []):
            groups.write_text(json.dumps(data))
            result = subprocess.run([TOOL, '--scene', str(self.scene), '--output', str(self.output),
                                    '--groups', str(groups)], capture_output=True, timeout=30)
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(self.output.exists())


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--tool', required=True)
    args, remaining = parser.parse_known_args()
    TOOL = str(Path(args.tool).resolve())
    unittest.main(argv=[__file__, *remaining])
