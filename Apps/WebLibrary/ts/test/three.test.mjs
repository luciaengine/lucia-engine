// LuciaRenderer over the stub engine, driven by real three.js objects: the coordinate
// conversion, what each render writes, and when engine meshes and materials are made and freed.

import assert from 'node:assert/strict';
import test from 'node:test';
import * as THREE from 'three';
import { Camera, Light, MeshRenderer, SkyEnvironment, Transform } from '../dist/src/components.js';
import { engineCameraTransformOf, engineTransformOf, mirrorTriangles } from '../dist/src/three/convert.js';
import { LuciaRenderer } from '../dist/src/three/lucia-renderer.js';
import { startEngine } from '../dist/test/harness.js';

const kTolerance = 1e-5;

function nearAll(actual, expected, message) {
    assert.equal(actual.length, expected.length, `${message}: length`);
    actual.forEach((value, i) => assert.ok(Math.abs(value - expected[i]) <= kTolerance, `${message}[${i}]: ${value} vs ${expected[i]}`));
}

async function startRenderer() {
    const started = await startEngine();
    const renderer = new LuciaRenderer({ engine: started.engine });
    return { ...started, renderer };
}

function renderedEntities(abi) {
    return [...abi.renderers.keys()];
}

test('a three.js world matrix converts by mirroring X', () => {
    const object = new THREE.Object3D();
    object.position.set(1, 2, 3);
    object.rotation.set(0.3, 0.5, 0.7);
    object.scale.set(2, 3, 4);
    object.updateMatrixWorld();
    const { position, basis } = engineTransformOf(object.matrixWorld.elements);
    nearAll(position, [-1, 2, 3], 'position');
    // S * M * S maps a mirrored point the way M maps the point, mirrored.
    const point = new THREE.Vector3(0.25, -0.5, 0.75).applyMatrix4(object.matrixWorld);
    const mirrored = [-0.25, -0.5, 0.75];
    const mapped = [0, 1, 2].map((r) => basis[r] * mirrored[0] + basis[3 + r] * mirrored[1] + basis[6 + r] * mirrored[2] + position[r]);
    nearAll(mapped, [-point.x, point.y, point.z], 'mapped point');
});

test('a three.js camera looking down -Z becomes an engine camera looking down the mirrored direction', () => {
    const camera = new THREE.PerspectiveCamera();
    camera.position.set(0, 0, 5);
    camera.lookAt(2, 0, 0);
    camera.updateMatrixWorld();
    const { basis } = engineCameraTransformOf(camera.matrixWorld.elements);
    const forward = new THREE.Vector3(0, 0, -1).transformDirection(camera.matrixWorld);
    nearAll(basis.slice(6, 9), [-forward.x, forward.y, forward.z], 'engine +Z is the mirrored view direction');
    const up = new THREE.Vector3(0, 1, 0).transformDirection(camera.matrixWorld);
    nearAll(basis.slice(3, 6), [-up.x, up.y, up.z], 'engine +Y is the mirrored up');
    const det = basis[0] * (basis[4] * basis[8] - basis[5] * basis[7]) - basis[3] * (basis[1] * basis[8] - basis[2] * basis[7]) +
        basis[6] * (basis[1] * basis[5] - basis[2] * basis[4]);
    assert.ok(Math.abs(det - 1) < kTolerance, `the camera basis is a rotation (det ${det})`);
});

test('triangles reverse their winding', () => {
    assert.deepEqual([...mirrorTriangles([0, 1, 2, 2, 1, 3], 0, 6)], [0, 2, 1, 2, 3, 1]);
    assert.deepEqual([...mirrorTriangles(null, 3, 3)], [3, 5, 4]);
});

test('a mesh uploads mirrored geometry once and draws through an engine entity', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute([0, 0, 0, 1, 0, 0, 0, 1, 0], 3));
    geometry.setAttribute('normal', new THREE.Float32BufferAttribute([0, 0, 1, 0, 0, 1, 0, 0, 1], 3));
    const mesh = new THREE.Mesh(geometry, new THREE.MeshStandardMaterial({ color: 0xff0000, roughness: 0.25, metalness: 1 }));
    mesh.position.set(2, 0, 0);
    scene.add(mesh);
    const camera = new THREE.PerspectiveCamera(60, 1, 0.1, 100);

    renderer.render(scene, camera);
    renderer.render(scene, camera);

    assert.equal(abi.meshes.size, 1, 'one engine mesh for one geometry, across two renders');
    const uploaded = [...abi.meshes.values()][0];
    nearAll(uploaded.positions, [0, 0, 0, -1, 0, 0, 0, 1, 0], 'positions mirror X');
    nearAll(uploaded.normals, [0, 0, 1, 0, 0, 1, 0, 0, 1], 'normals mirror X');
    assert.deepEqual(uploaded.indices, [0, 2, 1], 'the winding reverses');
    const [entity] = renderedEntities(abi);
    nearAll(renderer.lucia.scene.entityFor(entity).get(Transform).position, [-2, 0, 0], 'the entity sits at the mirrored position');
    const material = [...abi.materials.values()][0];
    nearAll(material.baseColor, [1, 0, 0, 1], 'base color');
    assert.equal(material.metallic, 1);
    assert.equal(material.roughness, 0.25);
    assert.equal(abi.calls.filter((c) => c === 'ge_tick').length, 2, 'each render runs one engine frame');
});

test('replacing position or index attributes at the same version refreshes the mesh', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera();
    const geometry = new THREE.PlaneGeometry();
    scene.add(new THREE.Mesh(geometry, new THREE.MeshStandardMaterial()));
    renderer.render(scene, camera);
    const position = geometry.attributes.position.clone();
    position.setX(0, 42);
    geometry.setAttribute('position', position);
    renderer.render(scene, camera);
    assert.equal([...abi.meshes.values()][0].positions[0], -42);
    const previousMesh = [...abi.meshes.keys()][0];
    geometry.setIndex(geometry.index.clone());
    renderer.render(scene, camera);
    assert.equal(abi.meshes.size, 1);
    assert.notEqual([...abi.meshes.keys()][0], previousMesh);
});

test('a changed material value updates the engine material; a transparent one makes a new material', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const material = new THREE.MeshStandardMaterial();
    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), material));
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    const first = [...abi.materials.keys()][0];

    material.roughness = 0.5;
    renderer.render(scene, camera);
    assert.ok(abi.calls.includes(`ge_material_update(${first})`), 'a value change is an update');
    assert.equal(abi.materials.get(first).roughness, 0.5);

    material.transparent = true;
    material.opacity = 0.5;
    renderer.render(scene, camera);
    assert.ok(!abi.materials.has(first), 'the opaque engine material is released');
    const second = [...abi.materials.values()][0];
    assert.equal(second.alphaMode, 2, 'blend');
    assert.equal(second.baseColor[3], 0.5, 'opacity is base color alpha');
    const [binding] = abi.renderers.values();
    assert.equal(binding.material, [...abi.materials.keys()][0], 'the entity draws with the new material');
});

test('geometry groups draw with their own materials', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const materials = Array.from({ length: 6 }, () => new THREE.MeshBasicMaterial());
    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), materials));
    renderer.render(scene, new THREE.PerspectiveCamera());
    assert.equal(abi.meshes.size, 6, 'one engine mesh per face group');
    assert.equal(abi.materials.size, 6);
    assert.equal(abi.renderers.size, 6);
    assert.ok([...abi.materials.values()].every((m) => m.shading === 1), 'MeshBasicMaterial is unlit');
});

test('one material draws the whole draw range; a material array draws each group within it', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const geometry = new THREE.CylinderGeometry(1, 1, 1, 6);
    const corners = geometry.index.count;
    assert.equal(geometry.groups.length, 3, 'side, top and bottom groups');
    scene.add(new THREE.Mesh(geometry, new THREE.MeshStandardMaterial()));
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    assert.equal(abi.meshes.size, 1, 'one mesh for one material, groups ignored');
    assert.equal([...abi.meshes.values()][0].indices.length, corners, 'every corner draws');

    geometry.setDrawRange(0, geometry.groups[0].count + 3);
    renderer.render(scene, camera);
    assert.equal([...abi.meshes.values()][0].indices.length, geometry.groups[0].count + 3, 'the draw range limits the mesh');

    scene.add(new THREE.Mesh(geometry, [new THREE.MeshBasicMaterial(), new THREE.MeshBasicMaterial(), new THREE.MeshBasicMaterial()]));
    renderer.render(scene, camera);
    const counts = [...abi.meshes.values()].map((m) => m.indices.length).sort((a, b) => a - b);
    assert.deepEqual(counts, [3, geometry.groups[0].count, geometry.groups[0].count + 3],
        'the array draws the side and the part of the top inside the draw range; the bottom is outside it');
});

test('removing, hiding and disposing frees what the engine held', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const geometry = new THREE.SphereGeometry();
    const material = new THREE.MeshLambertMaterial();
    const mesh = new THREE.Mesh(geometry, material);
    scene.add(mesh);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    assert.equal(abi.renderers.size, 1);

    mesh.visible = false;
    renderer.render(scene, camera);
    const destroyed = abi.calls.filter((c) => c.startsWith('ge_entity_destroy')).length;
    assert.ok(destroyed >= 1, 'a hidden mesh loses its entity');

    mesh.visible = true;
    renderer.render(scene, camera);
    scene.remove(mesh);
    renderer.render(scene, camera);
    geometry.dispose();
    material.dispose();
    renderer.render(scene, camera);
    assert.equal(abi.meshes.size, 0, 'a disposed geometry releases its engine mesh');
    assert.equal(abi.materials.size, 0, 'a disposed material releases its engine material');
});

test('lights, the camera and the background reach the engine in its units', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.background = new THREE.Color(0.25, 0.5, 0.75);
    const sun = new THREE.DirectionalLight(0xffffff, 3);
    sun.position.set(0, 10, 0);
    sun.castShadow = true;
    scene.add(sun);
    const spot = new THREE.SpotLight(0xffffff, 10, 0, Math.PI / 4, 0.5);
    scene.add(spot);
    scene.add(new THREE.HemisphereLight(0xffffff, 0x000000, 1));
    const camera = new THREE.PerspectiveCamera(50, 1, 0.5, 200);
    renderer.toneMappingExposure = 2;
    renderer.render(scene, camera);

    const lights = [...abi.renderers.keys()];
    assert.equal(lights.length, 0, 'lights draw no mesh');
    const lightEntities = [];
    engine.scene.query([Light]).forEachChunk((chunk) => { for (let i = 0; i < chunk.count; ++i) lightEntities.push(chunk.entity(i)); });
    assert.equal(lightEntities.length, 2, 'the default sun is gone; the directional and spot lights are there');
    const directional = lightEntities.map((e) => e.get(Light)).find((l) => l.type === 'Directional');
    assert.equal(directional.intensityUnit, 'Lux');
    assert.ok(Math.abs(directional.intensity - 3 * 203) < 1e-3, 'three.js units scale by the 203-nit reference white');
    assert.equal(directional.castsShadows, true);
    const spotValues = lightEntities.map((e) => e.get(Light)).find((l) => l.type === 'Spot');
    assert.ok(Math.abs(spotValues.outerAngle - Math.PI / 4) < 1e-6);
    assert.ok(Math.abs(spotValues.innerAngle - Math.PI / 8) < 1e-6);

    const cameraValues = engine.scene.camera.get(Camera);
    assert.equal(cameraValues.fovY, 50);
    assert.equal(cameraValues.exposureControl, 'Fixed');
    assert.equal(cameraValues.exposure, 2);
    const sky = engine.scene.sky.entity.get(SkyEnvironment);
    assert.equal(sky.mode, 'Gradient');
    const top = sky.gradientSkyTopColor;
    nearAll([top.r, top.g, top.b, top.a], [0.25, 0.5, 0.75, 1], 'the background color is the sky');
    assert.equal(sky.iblIntensity, 0, 'the background lights nothing');
});

test('shadow flags follow the object', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const mesh = new THREE.Mesh(new THREE.BoxGeometry(), new THREE.MeshStandardMaterial());
    scene.add(mesh);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    const entity = engine.scene.entityFor([...abi.renderers.keys()][0]);
    assert.equal(entity.get(MeshRenderer).shadowCasting, 'Off', 'three.js objects cast no shadow by default');
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    renderer.render(scene, camera);
    assert.equal(entity.get(MeshRenderer).shadowCasting, 'On');
    assert.equal(entity.get(MeshRenderer).receiveShadows, true);
});
