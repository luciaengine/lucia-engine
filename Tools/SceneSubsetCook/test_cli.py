import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zlib


def rgba_png(width, height, rgba):
    def chunk(name, body):
        return struct.pack('>I', len(body)) + name + body + struct.pack('>I', zlib.crc32(name + body))
    rows = b''.join(b'\0' + rgba[row*width*4:(row+1)*width*4] for row in range(height))
    return (b'\x89PNG\r\n\x1a\n'
            + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0))
            + chunk(b'IDAT', zlib.compress(rows))
            + chunk(b'IEND', b''))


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

    def run_tool(self, roots=None, success=True, output=None, framing=None, render=None, asset_root=None):
        command = [TOOL, '--scene', str(self.scene), '--output', str(output or self.output)]
        if roots is not None:
            self.selection.write_text(json.dumps(roots))
            command += ['--selection', str(self.selection)]
        if framing is not None:
            self.camera.write_text(json.dumps(framing))
            command += ['--framing', str(self.camera)]
        if render is not None:
            camera = self.root/'render-camera.json'
            camera.write_text(json.dumps(render))
            command += ['--render', str(camera)]
        if asset_root is not None:
            command += ['--asset-root', str(asset_root)]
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

    def test_headless_render_draws_parented_primitives_with_material_color_and_depth(self):
        for name, color in [('red', [1, 0, 0, 1]), ('blue', [0, 0, 1, 1])]:
            (self.root/f'{name}.material').write_text(json.dumps({
                'schemaVersion': 3,
                'materialName': name,
                'lightingModel': 'StandardPBR',
                'surfaceShader': 'Surfaces/standard_pbr.glsl',
                'properties': {'baseColor': color},
            }))
        self.scene.write_text(
            '[scene name="Render" version=1]\n'
            '[entity id="near" parent="root"]\nMeshRenderer.meshPrimitive=Cube\n'
            'MeshRenderer.material=[path="red.material"]\nTransform.scale=(3, 3, 1)\n'
            '[entity id="far"]\nMeshRenderer.meshPrimitive=Cube\n'
            'MeshRenderer.material=[path="blue.material"]\nTransform.position=(1000000000, 0, 7)\n'
            '[entity id="root"]\nTransform.position=(1000000000, 0, 4)\n'
            '[entity id="missing"]\nMeshRenderer.meshAsset=[path="missing.glb"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(render={'eye': [1000000000, 0, 0], 'target': [1000000000, 0, 1],
                              'width': 80, 'height': 48})
        report = json.loads((self.output/'render.json').read_text())
        self.assertEqual(report['sourceTriangles'], 24)
        self.assertEqual([entry['entityId'] for entry in report['entities']], ['near', 'far'])
        nearest, furthest = report['entities']
        self.assertEqual(nearest['material'], 'asset')
        self.assertEqual(nearest['materialName'], 'red')
        self.assertGreater(nearest['visiblePixels'], 0)
        self.assertEqual(furthest['visiblePixels'], 0)
        self.assertIn({'entityId': 'missing', 'reason': 'modelPathUnavailable', 'asset': 'missing.glb'},
                      report['skipped'])
        header = b'P6\n80 48\n255\n'
        image = (self.output/'render.ppm').read_bytes()
        self.assertTrue(image.startswith(header))
        pixels = image[len(header):]
        self.assertEqual(len(pixels), 80*48*3)
        central_pixel = (24*80 + 40)*3
        self.assertGreater(pixels[central_pixel], 100)
        self.assertEqual(pixels[central_pixel+1:central_pixel+3], b'\0\0')
        png = (self.output/'render.png').read_bytes()
        self.assertEqual(png[:8], b'\x89PNG\r\n\x1a\n')
        self.assertEqual(struct.unpack_from('>II', png, 16), (80, 48))
        self.assertEqual(report['image'], 'render.png')

    def test_headless_render_loads_gltf_triangles_and_clips_at_the_near_plane(self):
        triangle = struct.pack('<9f3H', 0, 0.2, 0.1, -0.8, -0.5, 2, 0.8, -0.5, 2, 0, 1, 2)
        assets = self.root/'source-assets'
        assets.mkdir()
        (assets/'triangle.gltf').write_text(json.dumps({
            'asset': {'version': '2.0'},
            'buffers': [{'uri': 'data:application/octet-stream;base64,'+base64.b64encode(triangle).decode(),
                         'byteLength': len(triangle)}],
            'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 36, 'target': 34962},
                            {'buffer': 0, 'byteOffset': 36, 'byteLength': 6, 'target': 34963}],
            'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                           'min': [-0.8, -0.5, 0.1], 'max': [0.8, 0.2, 2.0]},
                          {'bufferView': 1, 'componentType': 5123, 'count': 3, 'type': 'SCALAR'}],
            'materials': [{'name': 'Green', 'pbrMetallicRoughness': {'baseColorFactor': [0, 1, 0, 1]}}],
            'meshes': [{'primitives': [{'attributes': {'POSITION': 0}, 'indices': 1, 'material': 0}]}],
            'nodes': [{'mesh': 0}],
            'scenes': [{'nodes': [0]}],
            'scene': 0,
        }))
        self.scene.write_text('[scene name="Triangle" version=1]\n'
                              '[entity id="triangle"]\nMeshRenderer.meshAsset=[path="triangle.gltf"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(render={'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 80, 'height': 48,
                              'near': 0.5, 'far': 20}, asset_root=assets)
        report = json.loads((self.output/'render.json').read_text())
        self.assertEqual(report['skipped'], [])
        rendered, = report['entities']
        self.assertEqual(rendered['asset'], 'triangle.gltf')
        self.assertEqual(rendered['materialName'], 'Green')
        self.assertEqual(rendered['sourceTriangles'], 1)
        self.assertEqual(rendered['trianglesInFrustum'], 1)
        self.assertGreater(rendered['visiblePixels'], 0)
        self.assertLess(rendered['visiblePixels'], 80*48//2)

    def test_headless_render_samples_embedded_skin_animation(self):
        views, accessors = [], []
        data = bytearray()

        def accessor(values, layout, component_type, count, shape, **bounds):
            block = struct.pack(layout, *values)
            views.append({'buffer': 0, 'byteOffset': len(data), 'byteLength': len(block)})
            data.extend(block)
            accessors.append({'bufferView': len(views)-1, 'componentType': component_type,
                              'count': count, 'type': shape, **bounds})
            return len(accessors)-1

        position = accessor((-0.4, -0.5, 2, 0.4, -0.5, 2, 0, 0.5, 2), '<9f', 5126, 3, 'VEC3',
                            min=[-0.4, -0.5, 2], max=[0.4, 0.5, 2])
        joints = accessor((0, 0, 0, 0)*3, '<12B', 5121, 3, 'VEC4')
        weights = accessor((1, 0, 0, 0)*3, '<12f', 5126, 3, 'VEC4')
        times = accessor((0, 1), '<2f', 5126, 2, 'SCALAR', min=[0], max=[1])
        translations = accessor((0, 0, 0, 0.5, 0, -0.75), '<6f', 5126, 2, 'VEC3')
        (self.root/'skin.gltf').write_text(json.dumps({
            'asset': {'version': '2.0'},
            'buffers': [{'uri': 'data:application/octet-stream;base64,'+base64.b64encode(data).decode(),
                         'byteLength': len(data)}],
            'bufferViews': views, 'accessors': accessors,
            'meshes': [{'primitives': [{'attributes': {'POSITION': position, 'JOINTS_0': joints,
                                                      'WEIGHTS_0': weights}}]}],
            'nodes': [{'mesh': 0, 'skin': 0}, {'name': 'Joint'}],
            'skins': [{'joints': [1]}],
            'scenes': [{'nodes': [0, 1]}], 'scene': 0,
            'animations': [{'name': 'Move', 'samplers': [{'input': times, 'output': translations}],
                            'channels': [{'sampler': 0, 'target': {'node': 1, 'path': 'translation'}}]}],
        }))
        self.scene.write_text('[scene name="Skin" version=1]\n[entity id="skin"]\n'
                              'MeshRenderer.meshAsset=[path="skin.gltf"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        camera = {'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 80, 'height': 48}

        def render(name, animation=None):
            output = self.root/name
            request = camera if animation is None else {**camera, 'animation': animation}
            self.run_tool(render=request, output=output, asset_root=self.root)
            report = json.loads((output/'render.json').read_text())
            self.assertEqual(report['skipped'], [])
            return report['entities'][0], (output/'render.png').read_bytes()

        bind, bind_png = render('bind')
        start, start_png = render('start', {'clip': 0, 'seconds': 0})
        middle, middle_png = render('middle', {'clip': 0, 'seconds': 0.5})
        end, end_png = render('end', {'clip': 0, 'seconds': 2})
        missing, missing_png = render('missing', {'clip': 1, 'seconds': 0})
        self.assertTrue(bind['skinnedBindPose'])
        self.assertFalse(start['skinnedBindPose'])
        self.assertGreater(start['visiblePixels'], 0)
        self.assertEqual(middle['animation'], {'clip': 0, 'seconds': 0.5})
        self.assertEqual(end['animation'], {'clip': 0, 'seconds': 1})
        self.assertNotEqual(start_png, middle_png)
        self.assertNotEqual(middle_png, end_png)
        self.assertGreater(middle['visiblePixels'], start['visiblePixels'])
        self.assertTrue(missing['skinnedBindPose'])
        self.assertEqual(missing['animationWarning'], 'embeddedAnimationUnavailable')
        self.assertEqual(missing_png, bind_png)

    def test_headless_render_samples_gltf_morph_weights_and_rigid_parent_motion(self):
        data = bytearray()
        views, accessors = [], []

        def accessor(values, shape, **bounds):
            block = struct.pack(f'<{len(values)}f', *values)
            views.append({'buffer': 0, 'byteOffset': len(data), 'byteLength': len(block)})
            data.extend(block)
            accessors.append({'bufferView': len(views)-1, 'componentType': 5126,
                              'count': len(values)//(3 if shape == 'VEC3' else 1),
                              'type': shape, **bounds})
            return len(accessors)-1

        position = accessor((-0.4, -0.5, 2, 0.4, -0.5, 2, 0, 0.5, 2), 'VEC3',
                            min=[-0.4, -0.5, 2], max=[0.4, 0.5, 2])
        deltas = accessor((0, 0, 0, 0, 0, 0, 0, 0.75, 0), 'VEC3',
                          min=[0, 0, 0], max=[0, 0.75, 0])
        times = accessor((0, 1), 'SCALAR', min=[0], max=[1])
        weights = accessor((0, 1), 'SCALAR')
        translations = accessor((1, 0, 0, 1.5, 0, -0.75), 'VEC3')

        def clip(path, node, output):
            return {'samplers': [{'input': times, 'output': output}],
                    'channels': [{'sampler': 0, 'target': {'node': node, 'path': path}}]}

        (self.root/'animated.gltf').write_text(json.dumps({
            'asset': {'version': '2.0'},
            'buffers': [{'uri': 'data:application/octet-stream;base64,'+base64.b64encode(data).decode(),
                         'byteLength': len(data)}],
            'bufferViews': views, 'accessors': accessors,
            'meshes': [{'weights': [0], 'primitives': [{'attributes': {'POSITION': position},
                                                       'targets': [{'POSITION': deltas}]}]}],
            'nodes': [{'name': 'AnimatedParent', 'translation': [1, 0, 0], 'children': [1]},
                      {'name': 'MeshChild', 'mesh': 0}],
            'scenes': [{'nodes': [0]}], 'scene': 0,
            'animations': [clip('weights', 1, weights), clip('translation', 0, translations)],
        }))
        self.scene.write_text('[scene name="Animated" version=1]\n[entity id="animated"]\n'
                              'MeshRenderer.meshAsset=[path="animated.gltf"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        camera = {'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 80, 'height': 48}

        def render(name, animation=None):
            output = self.root/name
            request = camera if animation is None else {**camera, 'animation': animation}
            self.run_tool(render=request, output=output, asset_root=self.root)
            report = json.loads((output/'render.json').read_text())
            self.assertEqual(report['skipped'], [])
            return report['entities'][0], (output/'render.png').read_bytes()

        base, base_png = render('base')
        _, rigid_start = render('rigid_start', {'clip': 1, 'seconds': 0})
        self.assertEqual(rigid_start, base_png)
        for index, field in enumerate(('morphAnimation', 'rigidAnimation')):
            middle, middle_png = render(f'middle_{index}', {'clip': index, 'seconds': 0.5})
            end, end_png = render(f'end_{index}', {'clip': index, 'seconds': 2})
            self.assertTrue(middle[field])
            self.assertEqual(middle['animation'], {'clip': index, 'seconds': 0.5})
            self.assertEqual(end['animation'], {'clip': index, 'seconds': 1})
            self.assertGreater(middle['visiblePixels'], base['visiblePixels'])
            self.assertNotEqual(base_png, middle_png)
            self.assertNotEqual(middle_png, end_png)

    def test_headless_render_samples_gltf_uv1_srgb_and_mask_and_refuses_external_texture_symlinks(self):
        assets = self.root/'assets'
        assets.mkdir()
        image = rgba_png(2, 1, bytes([128, 0, 0, 0, 0, 128, 0, 255]))
        vertices = [
            -1.6, -0.75, 3, -0.2, -0.75, 3, -0.9, 0.75, 3,
            0.2, -0.75, 3, 1.6, -0.75, 3, 0.9, 0.75, 3,
        ]
        uv0 = [0.25, 0.5] * 6
        uv1 = [0.25, 0.5] * 3 + [0.75, 0.5] * 3
        geometry = struct.pack('<42f', *(vertices + uv0 + uv1))
        model = {
            'asset': {'version': '2.0'},
            'extensionsUsed': ['KHR_materials_unlit', 'KHR_texture_transform'],
            'buffers': [{'uri': 'data:application/octet-stream;base64,'+base64.b64encode(geometry).decode(),
                         'byteLength': len(geometry)}],
            'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 72, 'target': 34962},
                            {'buffer': 0, 'byteOffset': 72, 'byteLength': 48, 'target': 34962},
                            {'buffer': 0, 'byteOffset': 120, 'byteLength': 48, 'target': 34962}],
            'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 6, 'type': 'VEC3',
                           'min': [-1.6, -0.75, 3], 'max': [1.6, 0.75, 3]},
                          {'bufferView': 1, 'componentType': 5126, 'count': 6, 'type': 'VEC2'},
                          {'bufferView': 2, 'componentType': 5126, 'count': 6, 'type': 'VEC2'}],
            'images': [{'uri': 'data:image/png;base64,'+base64.b64encode(image).decode()}],
            'textures': [{'source': 0, 'sampler': 0}],
            'samplers': [{'wrapS': 33071, 'wrapT': 33071}],
            'materials': [{'name': 'Cutout', 'alphaMode': 'MASK', 'alphaCutoff': 0.5,
                           'extensions': {'KHR_materials_unlit': {}},
                           'pbrMetallicRoughness': {
                               'baseColorFactor': [1, 0.5, 1, 1],
                               'baseColorTexture': {'index': 0, 'texCoord': 0, 'extensions': {
                                   'KHR_texture_transform': {'texCoord': 1, 'offset': [0, 0]}
                               }},
                           }}],
            'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'TEXCOORD_0': 1, 'TEXCOORD_1': 2},
                                         'material': 0}]}],
            'nodes': [{'mesh': 0}],
            'scenes': [{'nodes': [0]}],
            'scene': 0,
        }
        model_file = assets/'texture.gltf'
        model_file.write_text(json.dumps(model))
        self.scene.write_text('[scene name="Textured" version=1]\n'
                              '[entity id="model"]\nMeshRenderer.meshAsset=[path="texture.gltf"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        camera = {'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 80, 'height': 48}

        self.run_tool(render=camera, asset_root=assets)
        entity, = json.loads((self.output/'render.json').read_text())['entities']
        self.assertEqual(entity['albedoTexture'], 'sampled')
        self.assertEqual(entity['albedoUvSet'], 1)
        self.assertEqual(entity['sourceTriangles'], 2)
        self.assertEqual(entity['trianglesWritingDepth'], 1)
        image_bytes = (self.output/'render.ppm').read_bytes()[len(b'P6\n80 48\n255\n'):]
        colors = [tuple(image_bytes[i:i+3]) for i in range(0, len(image_bytes), 3)]
        self.assertEqual(colors.count((0, 92, 0)), entity['visiblePixels'])
        self.assertGreater(entity['visiblePixels'], 0)

        outside = self.root/'outside.png'
        outside.write_bytes(image)
        (assets/'leak.png').symlink_to(outside)
        model['images'][0]['uri'] = 'leak.png'
        model_file.write_text(json.dumps(model))
        fallback = self.root/'fallback'
        self.run_tool(render=camera, asset_root=assets, output=fallback)
        fallback_entity, = json.loads((fallback/'render.json').read_text())['entities']
        self.assertEqual(fallback_entity['albedoTexture'], 'fallbackToBaseColor')
        self.assertGreater(fallback_entity['visiblePixels'], entity['visiblePixels'])

    def test_headless_render_falls_back_when_material_parent_is_unsupported(self):
        (self.root/'child.material').write_text(json.dumps({
            'schemaVersion': 3,
            'materialName': 'Child',
            'parent': '../outside.material',
        }))
        self.scene.write_text('[scene name="Fallback" version=1]\n[entity id="cube"]\n'
                              'MeshRenderer.meshPrimitive=Cube\nMeshRenderer.material=[path="child.material"]\n'
                              'Transform.position=(0, 0, 3)\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(render={'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 64, 'height': 48})
        entity, = json.loads((self.output/'render.json').read_text())['entities']
        self.assertEqual(entity['material'], 'default')
        self.assertEqual(entity['materialWarning'], 'materialPathOrLoadUnavailable')
        self.assertGreater(entity['visiblePixels'], 0)

    def test_headless_render_material_override_without_base_color_resets_embedded_base_color(self):
        assets = self.root/'assets'
        assets.mkdir()
        (assets/'green.png').write_bytes(rgba_png(1, 1, bytes([0, 255, 0, 255])))
        geometry = struct.pack('<15f',
                               -0.8, -0.5, 2, 0.8, -0.5, 2, 0, 0.5, 2,
                               0.5, 0.5, 0.5, 0.5, 0.5, 0.5)
        (assets/'embedded.gltf').write_text(json.dumps({
            'asset': {'version': '2.0'},
            'buffers': [{'uri': 'data:application/octet-stream;base64,'+base64.b64encode(geometry).decode(),
                         'byteLength': len(geometry)}],
            'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 36, 'target': 34962},
                            {'buffer': 0, 'byteOffset': 36, 'byteLength': 24, 'target': 34962}],
            'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                           'min': [-0.8, -0.5, 2], 'max': [0.8, 0.5, 2]},
                          {'bufferView': 1, 'componentType': 5126, 'count': 3, 'type': 'VEC2'}],
            'materials': [{'name': 'EmbeddedRedLowAlpha',
                           'pbrMetallicRoughness': {'baseColorFactor': [1, 0, 0, 0.2]}}],
            'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'TEXCOORD_0': 1}, 'material': 0}]}],
            'nodes': [{'mesh': 0}],
            'scenes': [{'nodes': [0]}],
            'scene': 0,
        }))
        (assets/'override.material').write_text(json.dumps({
            'schemaVersion': 3,
            'materialName': 'OverrideTex',
            'lightingModel': 'Unlit',
            'alphaMode': 'Mask',
            'properties': {'alphaCutoff': 0.5},
            'textures': {'albedoMap': {'path': 'green.png'}},
        }))
        self.scene.write_text('[scene name="Override" version=1]\n[entity id="mesh"]\n'
                              'MeshRenderer.meshAsset=[path="embedded.gltf"]\n'
                              'MeshRenderer.material=[path="override.material"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(render={'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 80, 'height': 48},
                      asset_root=assets)
        entity, = json.loads((self.output/'render.json').read_text())['entities']
        self.assertEqual(entity['material'], 'asset')
        self.assertEqual(entity['materialName'], 'OverrideTex')
        self.assertEqual(entity['albedoTexture'], 'sampled')
        self.assertGreater(entity['visiblePixels'], 0)
        image_bytes = (self.output/'render.ppm').read_bytes()[len(b'P6\n80 48\n255\n'):]
        colors = [tuple(image_bytes[i:i+3]) for i in range(0, len(image_bytes), 3)]
        self.assertEqual(colors.count((0, 255, 0)), entity['visiblePixels'])

    def test_headless_render_authored_material_albedo_texcoord_samples_requested_uv_set(self):
        assets = self.root/'assets'
        assets.mkdir()
        (assets/'albedo.png').write_bytes(rgba_png(2, 1, bytes([255, 0, 0, 255, 0, 0, 255, 255])))
        geometry = struct.pack('<21f',
                               -0.8, -0.5, 2, 0.8, -0.5, 2, 0, 0.5, 2,
                               0.25, 0.5, 0.25, 0.5, 0.25, 0.5,
                               0.75, 0.5, 0.75, 0.5, 0.75, 0.5)
        (assets/'two_uvs.gltf').write_text(json.dumps({
            'asset': {'version': '2.0'},
            'buffers': [{'uri': 'data:application/octet-stream;base64,'+base64.b64encode(geometry).decode(),
                         'byteLength': len(geometry)}],
            'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 36, 'target': 34962},
                            {'buffer': 0, 'byteOffset': 36, 'byteLength': 24, 'target': 34962},
                            {'buffer': 0, 'byteOffset': 60, 'byteLength': 24, 'target': 34962}],
            'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                           'min': [-0.8, -0.5, 2], 'max': [0.8, 0.5, 2]},
                          {'bufferView': 1, 'componentType': 5126, 'count': 3, 'type': 'VEC2'},
                          {'bufferView': 2, 'componentType': 5126, 'count': 3, 'type': 'VEC2'}],
            'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'TEXCOORD_0': 1, 'TEXCOORD_1': 2}}]}],
            'nodes': [{'mesh': 0}],
            'scenes': [{'nodes': [0]}],
            'scene': 0,
        }))
        (assets/'uv1.material').write_text(json.dumps({
            'schemaVersion': 3,
            'materialName': 'Uv1Material',
            'lightingModel': 'Unlit',
            'textures': {'albedoMap': {'path': 'albedo.png', 'texCoord': 1}},
        }))
        (assets/'uv2.material').write_text(json.dumps({
            'schemaVersion': 3,
            'materialName': 'Uv2Material',
            'lightingModel': 'Unlit',
            'textures': {'albedoMap': {'path': 'albedo.png', 'texCoord': 2}},
        }))
        camera = {'eye': [0, 0, 0], 'target': [0, 0, 1], 'width': 80, 'height': 48}
        self.scene.write_text('[scene name="AuthoredUv1" version=1]\n[entity id="mesh"]\n'
                              'MeshRenderer.meshAsset=[path="two_uvs.gltf"]\n'
                              'MeshRenderer.material=[path="uv1.material"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        self.run_tool(render=camera, asset_root=assets)
        entity, = json.loads((self.output/'render.json').read_text())['entities']
        self.assertEqual(entity['albedoTexture'], 'sampled')
        self.assertEqual(entity['albedoUvSet'], 1)
        self.assertGreater(entity['visiblePixels'], 0)
        image_bytes = (self.output/'render.ppm').read_bytes()[len(b'P6\n80 48\n255\n'):]
        colors = [tuple(image_bytes[i:i+3]) for i in range(0, len(image_bytes), 3)]
        self.assertEqual(colors.count((0, 0, 255)), entity['visiblePixels'])

        self.scene.write_text('[scene name="AuthoredUv2" version=1]\n[entity id="mesh"]\n'
                              'MeshRenderer.meshAsset=[path="two_uvs.gltf"]\n'
                              'MeshRenderer.material=[path="uv2.material"]\n')
        self.identity = hashlib.sha256(self.scene.read_bytes()).hexdigest()
        missing = self.root/'missing_uv2'
        self.run_tool(render=camera, asset_root=assets, output=missing)
        missing_entity, = json.loads((missing/'render.json').read_text())['entities']
        self.assertEqual(missing_entity['albedoTexture'], 'fallbackToBaseColor')
        self.assertEqual(missing_entity['albedoUvSet'], 2)

    def test_invalid_render_camera_leaves_no_output(self):
        camera = {'eye': [0, 0, 0], 'target': [0, 0, 1]}
        for invalid in (dict(camera, width=0), dict(camera, height=2.5), dict(camera, near=5, far=1)):
            with self.subTest(camera=invalid):
                self.run_tool(render=invalid, success=False)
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

    def test_baked_world_is_bound_to_disjoint_group_snapshots(self):
        groups = self.root/'groups.json'
        boxes = self.root/'boxes.json'
        groups.write_text(json.dumps({'village': ['child'], 'hill': ['unused']}))
        boxes.write_text(json.dumps({'village': [-4, 0, -4, 4, 5, 4], 'hill': [20, 0, -4, 28, 5, 4]}))
        command = [TOOL, '--scene', str(self.scene), '--groups', str(groups), '--world-bounds', str(boxes)]
        result = subprocess.run(command + ['--output', str(self.output)], capture_output=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        cells = json.loads((self.output/'world.json').read_text())['cells']
        self.assertEqual(cells['village']['entities'], 3)
        for name, cell in cells.items():
            data = (self.output/(name + '.scene.snapshot')).read_bytes()
            self.assertEqual(bytes(cell['sha256']), hashlib.sha256(data).digest())
        groups.write_text(json.dumps({'village': ['child'], 'hill': ['root']}))
        rejected = self.root/'rejected'
        result = subprocess.run(command + ['--output', str(rejected)], capture_output=True, timeout=30)
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((rejected/'complete.json').exists())
        self.assertFalse((rejected/'world.json').exists())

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
