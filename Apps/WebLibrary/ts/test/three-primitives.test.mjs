// LuciaRenderer's lines, points and sprites over the stub engine: the engine topology each
// uploads with, the quads sized points draw as, and the camera-facing sprite transform.

import assert from 'node:assert/strict';
import test from 'node:test';
import * as THREE from 'three';
import { LuciaRenderer } from '../dist/src/three/lucia-renderer.js';
import { fakeCanvas, startEngine } from '../dist/test/harness.js';

const kTolerance = 1e-5;
const kTriangles = 0;
const kLines = 1;
const kPoints = 2;

function nearAll(actual, expected, message) {
    assert.equal(actual.length, expected.length, `${message}: length`);
    actual.forEach((value, i) => assert.ok(Math.abs(value - expected[i]) <= kTolerance, `${message}[${i}]: ${value} vs ${expected[i]}`));
}

/** A renderer over a 600 CSS pixel high canvas at `pixelRatio` drawing-buffer pixels per CSS pixel. */
async function startRenderer(pixelRatio = 1) {
    const canvas = Object.assign(fakeCanvas(), { height: 600 * pixelRatio });
    const started = await startEngine({ canvas });
    return { ...started, renderer: new LuciaRenderer({ engine: started.engine }) };
}

function lineGeometry() {
    return new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(0, 0, 0), new THREE.Vector3(1, 0, 0), new THREE.Vector3(1, 1, 0)]);
}

function onlyMesh(abi) {
    assert.equal(abi.meshes.size, 1, 'one engine mesh');
    return [...abi.meshes.values()][0];
}

test('Line, LineSegments and LineLoop upload as engine line lists of their segments', async () => {
    const cases = [
        [THREE.Line, [0, 1, 1, 2]],
        [THREE.LineSegments, [0, 1]],
        [THREE.LineLoop, [0, 1, 1, 2, 2, 0]],
    ];
    for (const [Kind, segments] of cases) {
        const { abi, renderer } = await startRenderer();
        const scene = new THREE.Scene();
        scene.add(new Kind(lineGeometry(), new THREE.LineBasicMaterial({ color: 0x00ff00 })));
        renderer.render(scene, new THREE.PerspectiveCamera());
        const mesh = onlyMesh(abi);
        assert.equal(mesh.topology, kLines, `${Kind.name} is a line list`);
        assert.deepEqual(mesh.indices, segments, `${Kind.name} segments`);
        nearAll(mesh.positions, [0, 0, 0, -1, 0, 0, -1, 1, 0], `${Kind.name} positions mirror X`);
        nearAll(mesh.normals, [0, 1, 0, 0, 1, 0, 0, 1, 0], `${Kind.name} without normals gets +Y`);
        assert.equal([...abi.materials.values()][0].shading, 1, 'LineBasicMaterial is unlit');
    }
});

test('points of one pixel draw as an engine point list from the shared geometry', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.add(new THREE.Points(lineGeometry(), new THREE.PointsMaterial({ size: 1, sizeAttenuation: false })));
    renderer.render(scene, new THREE.PerspectiveCamera());
    const mesh = onlyMesh(abi);
    assert.equal(mesh.topology, kPoints);
    assert.deepEqual(mesh.indices, [0, 1, 2]);
});

test('larger points draw as world-space quads facing the camera, sized as three.js sizes them', async () => {
    const { abi, renderer } = await startRenderer(2);
    const geometry = new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(0, 0, -5)]);
    geometry.setAttribute('color', new THREE.Float32BufferAttribute([0.25, 0.5, 0.75], 3));
    const points = new THREE.Points(geometry, new THREE.PointsMaterial({ size: 2, vertexColors: true }));
    const scene = new THREE.Scene();
    scene.add(points);
    const camera = new THREE.PerspectiveCamera(90, 1, 0.1, 100);

    // Attenuated: size * tan(fovY / 2) = 2 world units across at any depth.
    renderer.render(scene, camera);
    let mesh = onlyMesh(abi);
    assert.equal(mesh.topology, kTriangles);
    nearAll(mesh.positions, [1, -1, -5, -1, -1, -5, -1, 1, -5, 1, 1, -5], 'corners left-bottom, right-bottom, right-top, left-top, X mirrored');
    nearAll(mesh.uvs, [0, 0, 1, 0, 1, 1, 0, 1], 'uv 0 to 1, v up');
    nearAll(mesh.colors, [0.25, 0.5, 0.75, 1, 0.25, 0.5, 0.75, 1, 0.25, 0.5, 0.75, 1, 0.25, 0.5, 0.75, 1], 'the color repeats');
    assert.deepEqual(mesh.indices, [0, 2, 1, 0, 3, 2], 'counterclockwise from the camera, in engine winding');
    const [entity] = abi.renderers.keys();
    nearAll(abi.transformMatrix(entity), [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1], 'quads are in world space');

    abi.calls.length = 0;
    camera.position.set(0, 0, 1);
    renderer.render(scene, camera);
    assert.equal(abi.calls.filter((c) => c.startsWith('ge_mesh_create')).length, 0, 'a camera that only moves keeps attenuated quads');

    camera.rotation.y = Math.PI / 2;
    renderer.render(scene, camera);
    mesh = onlyMesh(abi);
    nearAll(mesh.positions.slice(0, 3), [0, -1, -4], 'a turned camera turns the quads: right is now -Z');

    // Not attenuated: 60 pixels at depth 5 over a 600 pixel canvas, tan(fovY / 2) = 1, is 1 world unit.
    camera.position.set(0, 0, 0);
    camera.rotation.y = 0;
    points.material.size = 60;
    points.material.sizeAttenuation = false;
    renderer.render(scene, camera);
    nearAll(onlyMesh(abi).positions.slice(0, 3), [0.5, -0.5, -5], 'half of 1 world unit');
});

test('a sprite faces the camera at its center, scale and rotation', async () => {
    const { abi, renderer } = await startRenderer();
    const sprite = new THREE.Sprite(new THREE.SpriteMaterial({ color: 0xffffff }));
    sprite.position.set(1, 2, -5);
    sprite.scale.set(2, 3, 1);
    sprite.center.set(0, 0);
    const scene = new THREE.Scene();
    scene.add(sprite);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    assert.equal([...abi.materials.values()][0].shading, 1, 'SpriteMaterial is unlit');
    const [entity] = abi.renderers.keys();
    // three.js: right * 2 and up * 3, at the position moved so the bottom-left corner sits on it; X mirrors.
    nearAll(abi.transformMatrix(entity), [2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 1, 0, -2, 3.5, -5, 1], 'facing an unturned camera');

    camera.rotation.y = Math.PI / 2;
    sprite.material.rotation = Math.PI / 2;
    renderer.render(scene, camera);
    // The camera's right is -Z and its back +X. The quarter turn puts the sprite's X on the camera's
    // up and its Y on the camera's left (+Z). In three.js the position is (1, 3, -3.5).
    nearAll(abi.transformMatrix(entity), [0, -2, 0, 0, 0, 0, 3, 0, -1, 0, 0, 0, -1, 3, -3.5, 1], 'facing a turned camera');
});
