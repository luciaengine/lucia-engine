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
    assert.equal(abi.calls.filter((c) => c === 'ge_tick').length, 0, 'a render does not tick');
    await Promise.resolve();
    assert.equal(abi.calls.filter((c) => c === 'ge_tick').length, 1, 'the two renders of one task run one engine frame');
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

test('scene.fog is a global distance fog in the fog color, and leaving it removes the fog', async () => {
    const HeightFogEffect = { name: 'HeightFogEffect' };
    const fogs = (engine) => {
        const found = [];
        engine.scene.query([HeightFogEffect]).forEachChunk((chunk) => { for (let i = 0; i < chunk.count; ++i) found.push(chunk.entity(i)); });
        return found.map((e) => e.get(HeightFogEffect));
    };
    const { engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    assert.equal(fogs(engine).length, 0, 'no fog without scene.fog');

    scene.fog = new THREE.Fog(new THREE.Color(0.5, 0.25, 1), 10, 50);
    renderer.render(scene, camera);
    let [fog] = fogs(engine);
    assert.equal(fog.distanceFalloff, 'Linear');
    assert.equal(fog.minDistance, 10);
    assert.equal(fog.maxDistance, 50);
    assert.equal(fog.colorMode, 'FixedColor');
    nearAll(fog.emissive, [0.5, 0.25, 1], 'the fog color is scene-linear, where 1 is the reference white of the background');
    assert.equal(fog.skyEnabled, false, 'the background stays clear');
    assert.equal(fog.sunIntensity, 0, 'the fog takes no light');

    scene.fog = new THREE.FogExp2(0xffffff, 0.02);
    renderer.render(scene, camera);
    assert.equal(fogs(engine).length, 1, 'one fog entity');
    [fog] = fogs(engine);
    assert.equal(fog.distanceFalloff, 'ExponentialSquared');
    assert.equal(fog.minDistance, 0);
    assert.ok(Math.abs(fog.maxDistance - 100) < 1e-3, '4 (d / maxDistance)^2 is (0.02 d)^2');

    scene.fog = null;
    renderer.render(scene, camera);
    assert.equal(fogs(engine).length, 0, 'the fog leaves with scene.fog');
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

function dataTexture(width, height, rgba, options = {}) {
    const texture = new THREE.DataTexture(new Uint8Array(rgba), width, height);
    Object.assign(texture, options);
    texture.needsUpdate = true;
    return texture;
}

function texturedScene(material) {
    const scene = new THREE.Scene();
    scene.add(new THREE.Mesh(new THREE.PlaneGeometry(), material));
    return { scene, camera: new THREE.PerspectiveCamera() };
}

test('a map uploads once, binds the base color slot, updates in place and goes with dispose', async () => {
    const { abi, renderer } = await startRenderer();
    const map = dataTexture(2, 1, [255, 0, 0, 255, 0, 255, 0, 255], { colorSpace: THREE.SRGBColorSpace });
    const { scene, camera } = texturedScene(new THREE.MeshStandardMaterial({ map }));
    renderer.render(scene, camera);
    renderer.render(scene, camera);
    assert.equal(abi.textures.size, 1, 'one engine texture across two renders');
    const [[handle, texture]] = abi.textures;
    assert.deepEqual(texture.rgba, [255, 0, 0, 255, 0, 255, 0, 255]);
    assert.equal(texture.srgb, 1, 'an sRGB map is sRGB');
    assert.equal(texture.usage, 0);
    assert.equal(texture.format, 0, 'an 8-bit map packs the RGBA8 format');
    const [material] = abi.materials.keys();
    assert.equal(abi.slots.get(material)[0].texture, handle, 'the base color slot binds the map');
    assert.equal(abi.calls.filter((c) => c.startsWith('ge_material_set_texture')).length, 1, 'an unchanged slot is not sent again');

    map.image.data.set([0, 0, 255, 255, 0, 0, 255, 255]);
    map.needsUpdate = true;
    renderer.render(scene, camera);
    assert.equal(texture.uploads, 2, 'new pixels of the same size update the texture in place');
    assert.deepEqual(texture.rgba.slice(0, 4), [0, 0, 255, 255]);

    map.image = { data: new Uint8Array(16).fill(9), width: 2, height: 2 };
    map.needsUpdate = true;
    renderer.render(scene, camera);
    assert.ok(!abi.textures.has(handle), 'a new size makes a new texture');
    const [resized] = abi.textures.keys();
    assert.equal(abi.slots.get(material)[0].texture, resized, 'the slot binds the new texture');

    map.dispose();
    assert.equal(abi.textures.size, 0, 'a disposed texture releases its engine texture');
    assert.equal(abi.slots.get(material)[0], undefined, 'and its slot returns to the default');
    renderer.render(scene, camera);
    assert.equal(abi.textures.size, 1, 'as in three.js, a disposed texture still in use uploads again');
    scene.children[0].material.map = null;
    renderer.render(scene, camera);
    assert.equal(abi.slots.get(material)[0], undefined, 'a removed map clears its slot');
});

test('pixels expand to RGBA8 and flip their rows where three.js flips them', async () => {
    const { abi, renderer } = await startRenderer();
    const map = dataTexture(1, 2, [10, 20, 30, 40, 50, 60], { format: THREE.RGBFormat, flipY: true });
    const { scene, camera } = texturedScene(new THREE.MeshBasicMaterial({ map }));
    renderer.render(scene, camera);
    const [texture] = abi.textures.values();
    assert.deepEqual(texture.rgba, [40, 50, 60, 255, 10, 20, 30, 255], 'RGB gains opaque alpha; flipY reverses the rows');
    assert.equal(texture.srgb, 0, 'a map without a color space is linear');
});

test('a texture samples with its UV matrix, wrap and filter', async () => {
    const { abi, renderer } = await startRenderer();
    const map = dataTexture(1, 1, [255, 255, 255, 255], {
        wrapS: THREE.MirroredRepeatWrapping, wrapT: THREE.MirroredRepeatWrapping, magFilter: THREE.NearestFilter,
    });
    map.repeat.set(2, 3);
    map.offset.set(0.25, 0.5);
    map.rotation = 0.5;
    const { scene, camera } = texturedScene(new THREE.MeshStandardMaterial({ map }));
    renderer.render(scene, camera);
    const [slots] = abi.slots.values();
    const e = map.matrix.elements;
    nearAll(slots[0].transform, [e[0], e[3], e[6], 0, e[1], e[4], e[7], 0], 'the two rows of Texture.matrix');
    assert.equal(slots[0].wrap, 2, 'mirrored repeat');
    assert.equal(slots[0].filter, 0, 'nearest');

    map.magFilter = THREE.LinearFilter;
    map.minFilter = THREE.LinearMipmapLinearFilter;
    map.generateMipmaps = true;
    map.wrapS = map.wrapT = THREE.ClampToEdgeWrapping;
    renderer.render(scene, camera);
    assert.equal(slots[0].wrap, 1, 'clamp');
    assert.equal(slots[0].filter, 2, 'linear between mips');
});

test('separate roughness and metalness maps pack into the engine layout; one shared map binds as it is', async () => {
    const { abi, renderer } = await startRenderer();
    const roughnessMap = dataTexture(1, 1, [0, 100, 0, 255]);
    const metalnessMap = dataTexture(1, 1, [0, 0, 200, 255]);
    const material = new THREE.MeshStandardMaterial({ roughnessMap, metalnessMap });
    const { scene, camera } = texturedScene(material);
    renderer.render(scene, camera);
    const [packed] = abi.textures.values();
    assert.deepEqual(packed.rgba, [255, 100, 200, 255], 'roughness in G, metalness in B');

    material.metalnessMap = roughnessMap;
    renderer.render(scene, camera);
    const [slots] = abi.slots.values();
    assert.deepEqual(abi.textures.get(slots[2].texture).rgba, [0, 100, 0, 255], 'a shared map binds directly');

    material.metalnessMap = null;
    renderer.render(scene, camera);
    assert.deepEqual(abi.textures.get(slots[2].texture).rgba, [255, 100, 255, 255], 'a missing map leaves its channel at 1');
});

test('an alpha map becomes the base color alpha; normal maps are linear normals; an unlit material has only a base color', async () => {
    const { abi, renderer } = await startRenderer();
    const map = dataTexture(1, 1, [10, 20, 30, 255]);
    const alphaMap = dataTexture(1, 1, [0, 77, 0, 255]);
    const normalMap = dataTexture(1, 1, [128, 128, 255, 255]);
    const standard = new THREE.MeshStandardMaterial({ map, alphaMap, normalMap, transparent: true });
    const scene = new THREE.Scene();
    scene.add(new THREE.Mesh(new THREE.PlaneGeometry(), standard));
    scene.add(new THREE.Mesh(new THREE.PlaneGeometry(), new THREE.MeshBasicMaterial({ map, aoMap: normalMap })));
    renderer.render(scene, new THREE.PerspectiveCamera());

    const textureOf = (material, slot) => abi.textures.get(abi.slots.get(material)[slot]?.texture);
    const [standardHandle, unlitHandle] = [...abi.materials.keys()];
    assert.deepEqual(textureOf(standardHandle, 0).rgba, [10, 20, 30, 77], 'alphaMap G is the alpha');
    assert.equal(textureOf(standardHandle, 1).usage, 1, 'the normal map uploads as a normal map');
    assert.equal(textureOf(standardHandle, 1).srgb, 0);
    assert.equal(abi.slots.get(unlitHandle).filter(Boolean).length, 1, 'the unlit material binds only its base color');
});

test('a material made again for a new shader binds its textures again', async () => {
    const { abi, renderer } = await startRenderer();
    const map = dataTexture(1, 1, [1, 2, 3, 255]);
    const material = new THREE.MeshStandardMaterial({ map });
    const { scene, camera } = texturedScene(material);
    renderer.render(scene, camera);
    material.transparent = true;
    renderer.render(scene, camera);
    const [handle] = abi.materials.keys();
    assert.equal(abi.slots.get(handle)?.[0]?.texture, [...abi.textures.keys()][0], 'the new engine material binds the map');
    assert.equal(abi.textures.size, 1, 'the texture is not uploaded again');
});

async function renderedMaterial(material, geometry = new THREE.BoxGeometry()) {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.add(new THREE.Mesh(geometry, material));
    renderer.render(scene, new THREE.PerspectiveCamera());
    return { abi, material: [...abi.materials.values()][0] };
}

test('a physical material picks the shading of its active lobes and sends their values', async () => {
    const standard = await renderedMaterial(new THREE.MeshPhysicalMaterial());
    assert.equal(standard.material.shading, 0, 'no lobe is active: standard shading');

    const layered = await renderedMaterial(new THREE.MeshPhysicalMaterial({
        clearcoat: 0.8, clearcoatRoughness: 0.2, sheen: 0.5, sheenColor: 0xff0000, sheenRoughness: 0.4,
        iridescence: 1, iridescenceIOR: 1.6, iridescenceThicknessRange: [100, 600], anisotropy: 0.7,
        anisotropyRotation: 0.3, ior: 1.4, specularIntensity: 0.6, specularColor: 0x00ff00,
    }));
    assert.equal(layered.material.shading, 2, 'layered');
    nearAll(layered.material.physical, [1.4, 0.6, 0, 1, 0, 0.8, 0.2, 0.5, 0, 0, 0.4, 1, 1.6, 600, 0.7, 0.3,
        0, 0, 1, 1, 1, 0], 'ior, specular, coat, sheen times its weight, thin film, anisotropy, no transmission');

    const transmissive = await renderedMaterial(new THREE.MeshPhysicalMaterial({
        transmission: 0.9, thickness: 0.5, attenuationColor: 0x0000ff, attenuationDistance: 2, clearcoat: 1,
    }));
    assert.equal(transmissive.material.shading, 3, 'transmission wins over the layered lobes');
    nearAll(transmissive.material.physical.slice(16), [0.9, 0.5, 0, 0, 1, 2], 'transmission, thickness, attenuation');
    const infinite = await renderedMaterial(new THREE.MeshPhysicalMaterial({ transmission: 1 }));
    assert.equal(infinite.material.physical[21], 0, 'an infinite attenuation distance is 0: no attenuation');
});

test('a lobe weight change updates the material; turning a lobe on makes a new one', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const material = new THREE.MeshPhysicalMaterial({ clearcoat: 0.5 });
    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), material));
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    const first = [...abi.materials.keys()][0];
    material.clearcoat = 0.9;
    renderer.render(scene, camera);
    assert.ok(abi.calls.includes(`ge_material_update(${first})`), 'a weight change is an update');
    nearAll([abi.materials.get(first).physical[5]], [0.9], 'clearcoat');
    material.transmission = 1;
    renderer.render(scene, camera);
    assert.ok(!abi.materials.has(first), 'the layered material is released');
    assert.equal([...abi.materials.values()][0].shading, 3, 'transmissive');
});

test('three.js blending maps to the engine blend state', async () => {
    const normalOpaque = await renderedMaterial(new THREE.MeshStandardMaterial());
    assert.equal(normalOpaque.material.alphaMode, 0, 'normal blending without transparent is opaque');

    const presets = [
        [THREE.NormalBlending, true, [6, 7, 0, 1, 7, 0]],
        [THREE.AdditiveBlending, false, [6, 1, 0, 6, 1, 0]],
        [THREE.SubtractiveBlending, false, [0, 3, 0, 0, 1, 0]],
        [THREE.MultiplyBlending, false, [0, 2, 0, 0, 2, 0]],
    ];
    for (const [blending, transparent, blend] of presets) {
        const { material } = await renderedMaterial(new THREE.MeshStandardMaterial({ blending, transparent }));
        assert.equal(material.alphaMode, 2, `blending ${blending} blends`);
        assert.deepEqual(material.blend, blend, `blending ${blending}`);
    }

    const custom = await renderedMaterial(new THREE.MeshBasicMaterial({
        blending: THREE.CustomBlending, blendSrc: THREE.DstColorFactor, blendDst: THREE.OneMinusSrcAlphaFactor,
        blendEquation: THREE.ReverseSubtractEquation, blendSrcAlpha: THREE.OneFactor, blendDstAlpha: THREE.ZeroFactor,
        blendEquationAlpha: THREE.MaxEquation,
    }));
    assert.deepEqual(custom.material.blend, [4, 7, 2, 1, 0, 4], 'custom factors and equations');
    const none = await renderedMaterial(new THREE.MeshStandardMaterial({ blending: THREE.NoBlending, transparent: true }));
    assert.equal(none.material.alphaMode, 0, 'no blending draws opaque');
});

test('depth write and depth test reach the engine and choose the pipeline', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const material = new THREE.MeshStandardMaterial();
    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), material));
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    const first = [...abi.materials.values()][0];
    assert.deepEqual([first.depthWrite, first.depthTest], [1, 1]);
    material.depthWrite = false;
    material.depthTest = false;
    renderer.render(scene, camera);
    const second = [...abi.materials.values()][0];
    assert.equal(abi.materials.size, 1, 'the old material goes');
    assert.deepEqual([second.depthWrite, second.depthTest], [0, 0]);
});

test('a BackSide material draws a turned-over copy of the geometry', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute([0, 0, 0, 1, 0, 0, 0, 1, 0], 3));
    geometry.setAttribute('normal', new THREE.Float32BufferAttribute([0, 0, 1, 0, 0, 1, 0, 0, 1], 3));
    geometry.setAttribute('tangent', new THREE.Float32BufferAttribute([1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1], 4));
    const front = new THREE.Mesh(geometry, new THREE.MeshStandardMaterial());
    const back = new THREE.Mesh(geometry, new THREE.MeshStandardMaterial({ side: THREE.BackSide }));
    scene.add(front, back);
    renderer.render(scene, new THREE.PerspectiveCamera());

    assert.equal(abi.meshes.size, 2, 'the front and the back share no mesh');
    // The front material is made first, so its handle is the lower one.
    const [frontMesh, backMesh] = [...abi.renderers.values()].sort((a, b) => a.material - b.material)
        .map((binding) => abi.meshes.get(binding.mesh));
    assert.deepEqual(frontMesh.indices, [0, 2, 1]);
    assert.deepEqual(backMesh.indices, [0, 1, 2], 'the back faces wind the other way');
    nearAll(backMesh.normals, [0, 0, -1, 0, 0, -1, 0, 0, -1], 'normals turn over');
    nearAll(backMesh.tangents.slice(0, 4), [1, 0, 0, 1], 'the mirrored tangent (-1, 0, 0, -1) turns over');
    nearAll(backMesh.positions, frontMesh.positions, 'positions are the same');
    for (const material of abi.materials.values()) assert.equal(material.doubleSided, 0, 'BackSide draws one side');
});

test('unsupported physical parts warn once with what draws instead', async () => {
    const warnings = [];
    const warn = console.warn;
    console.warn = (message) => warnings.push(message);
    try {
        const texture = new THREE.DataTexture(new Uint8Array(4), 1, 1);
        texture.needsUpdate = true;
        await renderedMaterial(new THREE.MeshPhysicalMaterial({ clearcoat: 1, clearcoatMap: texture, dispersion: 1,
            depthFunc: THREE.GreaterDepth }));
    } finally {
        console.warn = warn;
    }
    for (const part of ['clearcoatMap is not supported', 'dispersion is not supported', 'depthFunc other than LessEqualDepth']) {
        assert.ok(warnings.some((message) => message.includes(part)), `warns: ${part}`);
    }
});

/** The mesh entities of `abi` and their mirrored engine positions, by entity id. */
function enginePositions(abi) {
    return new Map([...abi.renderers.keys()].map((entity) => [entity, abi.transformPosition(entity)]));
}

test('every moved mesh transform reaches the engine in one call per render', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const geometry = new THREE.BoxGeometry();
    const material = new THREE.MeshStandardMaterial();
    const meshes = [0, 1, 2].map((i) => { const mesh = new THREE.Mesh(geometry, material); mesh.position.x = i; scene.add(mesh); return mesh; });
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);
    assert.deepEqual(abi.calls.filter((c) => c.startsWith('ge_transforms_set')), ['ge_transforms_set(3)']);
    abi.calls.length = 0;
    renderer.render(scene, camera);
    assert.equal(abi.calls.filter((c) => c.startsWith('ge_transforms_set')).length, 0, 'nothing moved: no call');
    meshes[1].position.y = 4;
    renderer.render(scene, camera);
    assert.deepEqual(abi.calls.filter((c) => c.startsWith('ge_transforms_set')), ['ge_transforms_set(1)']);
    assert.ok([...enginePositions(abi).values()].some(([x, y]) => x === -1 && y === 4), 'the moved mesh is at (-1, 4, 0)');
});

test('an InstancedMesh uses a single bulk GPUScene instance batch without ECS entities', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const instanced = new THREE.InstancedMesh(new THREE.BoxGeometry(), new THREE.MeshStandardMaterial(), 3);
    instanced.position.set(0, 1, 0);
    for (let i = 0; i < 3; ++i) {
        instanced.setMatrixAt(i, new THREE.Matrix4().makeTranslation(i + 1, 0, 0));
        instanced.setColorAt(i, new THREE.Color(i / 2, 1, 0));
    }
    scene.add(instanced);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);

    assert.equal(abi.renderers.size, 0, 'zero ECS entities for InstancedMesh');
    assert.equal(abi.instanceBatches.size, 1, 'one bulk batch');
    const [batchId, batch] = [...abi.instanceBatches.entries()][0];
    assert.equal(batch.count, 3, 'batch holds all three instances');
    assert.deepEqual(
        abi.calls.filter((c) => c.startsWith('ge_instance_batch_')),
        [
            `ge_instance_batch_create(${batch.mesh}, ${batch.material}, 3, 0, 0)`,
            `ge_instance_batch_set_transforms(${batchId}, 3)`,
            `ge_instance_batch_set_colors(${batchId}, 3)`,
        ],
    );

    abi.calls.length = 0;
    renderer.render(scene, camera);
    assert.deepEqual(abi.calls.filter((c) => c.startsWith('ge_instance_batch_')), [], 'unchanged batch does zero uploads');

    abi.calls.length = 0;
    instanced.setMatrixAt(2, new THREE.Matrix4().makeTranslation(9, 0, 0));
    instanced.instanceMatrix.needsUpdate = true;
    renderer.render(scene, camera);
    assert.deepEqual(
        abi.calls.filter((c) => c.startsWith('ge_instance_batch_')),
        [`ge_instance_batch_set_transforms(${batchId}, 3)`],
        'only transforms upload when colors did not change',
    );

    instanced.count = 1;
    renderer.render(scene, camera);
    assert.equal(abi.instanceBatches.size, 1, 'batch resized to new count');
    assert.equal([...abi.instanceBatches.values()][0].count, 1);
});

test('an InstancedMesh keeps its transforms on hosts without bulk instance batches', async () => {
    const { abi, renderer } = await startRenderer();
    abi.ge_instance_batch_create = undefined;
    const scene = new THREE.Scene();
    const camera = new THREE.PerspectiveCamera();
    const mesh = new THREE.InstancedMesh(new THREE.BoxGeometry(), new THREE.MeshStandardMaterial(), 2);
    mesh.position.y = 3;
    mesh.count = 1;
    scene.add(mesh);
    renderer.render(scene, camera);
    assert.equal(abi.renderers.size, 1);
    mesh.setMatrixAt(0, new THREE.Matrix4().makeTranslation(4, 0, 0));
    mesh.instanceMatrix.needsUpdate = true;
    renderer.render(scene, camera);
    nearAll([...enginePositions(abi).values()][0], [-4, 3, 0], 'moved single instance');
    mesh.count = 2;
    renderer.render(scene, camera);
    assert.equal(abi.renderers.size, 2);
    assert.equal(abi.instanceBatches.size, 0);
});

test('a BatchedMesh draws each visible instance with the mesh of its geometry range', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const batched = new THREE.BatchedMesh(4, 1000, 2000, new THREE.MeshStandardMaterial());
    const box = batched.addGeometry(new THREE.BoxGeometry());
    const plane = batched.addGeometry(new THREE.PlaneGeometry());
    const ids = [box, plane, box].map((geometry, i) => {
        const id = batched.addInstance(geometry);
        batched.setMatrixAt(id, new THREE.Matrix4().makeTranslation(i, 0, 0));
        return id;
    });
    batched.setColorAt(ids[1], new THREE.Color(1, 0, 0));
    scene.add(batched);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);

    assert.equal(abi.renderers.size, 3);
    assert.equal(abi.meshes.size, 2, 'one engine mesh per geometry');
    const vertexCounts = [...abi.meshes.values()].map((mesh) => mesh.positions.length / 3).sort((a, b) => a - b);
    assert.deepEqual(vertexCounts, [4, 24], 'each mesh holds only its own range');
    for (const mesh of abi.meshes.values()) {
        assert.ok(Math.max(...mesh.indices) < mesh.positions.length / 3, 'indices start at the range');
    }
    const red = [...abi.renderers.keys()].filter((entity) => abi.floats(entity, 'InstanceColor', 'Color')[1] === 0);
    assert.equal(red.length, 1, 'one instance is red');
    nearAll(abi.transformPosition(red[0]), [-1, 0, 0], 'the red instance sits at its matrix, mirrored');

    batched.setVisibleAt(ids[0], false);
    renderer.render(scene, camera);
    assert.equal(abi.renderers.size, 2, 'a hidden instance loses its entity');
});

test('an orthographic camera takes its frustum height and its frustum center', async () => {
    const { engine, renderer } = await startRenderer();
    const camera = new THREE.OrthographicCamera(-2, 6, 3, -1, 0.1, 50);
    camera.zoom = 2;
    camera.updateProjectionMatrix();
    renderer.render(new THREE.Scene(), camera);
    const values = engine.scene.camera.get(Camera);
    assert.equal(values.perspective, false);
    assert.equal(values.orthographicSize, 2, '(top - bottom) / zoom');
    // The frustum center is (2, 1) / zoom = (1, 0.5) in the camera's plane; X mirrors.
    nearAll(engine.scene.camera.get(Transform).position, [-1, 0.5, 0], 'the camera moves to the frustum center');
});

/** A box whose upper half follows a second bone, parented under the mesh at `x`. */
function skinnedBox(x) {
    const geometry = new THREE.BoxGeometry(1, 2, 1);
    const position = geometry.attributes.position;
    const joints = [];
    const weights = [];
    for (let i = 0; i < position.count; ++i) {
        joints.push(position.getY(i) > 0 ? 1 : 0, 0, 0, 0);
        weights.push(1, 0, 0, 0);
    }
    geometry.setAttribute('skinIndex', new THREE.Uint16BufferAttribute(joints, 4));
    geometry.setAttribute('skinWeight', new THREE.Float32BufferAttribute(weights, 4));
    const root = new THREE.Bone();
    const tip = new THREE.Bone();
    tip.position.y = 1;
    root.add(tip);
    const mesh = new THREE.SkinnedMesh(geometry, new THREE.MeshStandardMaterial());
    mesh.position.x = x;
    mesh.add(root);
    mesh.updateMatrixWorld(true);
    mesh.bind(new THREE.Skeleton([root, tip]));
    return { mesh, tip, joints };
}

test('a SkinnedMesh uploads its joints and weights and poses an engine skin with mirrored skin matrices', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const { mesh, tip, joints } = skinnedBox(2);
    scene.add(mesh);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);

    const [entity, binding] = [...abi.renderers.entries()][0];
    const uploaded = abi.meshes.get(binding.mesh);
    assert.deepEqual(uploaded.joints, joints, 'skin indices become the mesh joints');
    assert.equal(uploaded.weights.length, joints.length);
    assert.equal(abi.skins.size, 1);
    const [skin, state] = [...abi.skins.entries()][0];
    assert.equal(state.jointCount, 2);
    assert.equal(abi.skinBindings.get(entity), skin, 'the draw entity follows the skin');
    nearAll(state.pose, [...new THREE.Matrix4().toArray(), ...new THREE.Matrix4().toArray()], 'the bind pose is identity');

    tip.position.x = 0.5;
    tip.rotation.z = Math.PI / 2;
    renderer.render(scene, camera);
    const expected = new THREE.Matrix4().multiplyMatrices(mesh.bindMatrixInverse, tip.matrixWorld)
        .multiply(mesh.skeleton.boneInverses[1]).multiply(mesh.bindMatrix).toArray();
    const mirrored = expected.map((value, i) => ((i % 4 === 0) !== (Math.floor(i / 4) === 0) ? -value : value));
    nearAll(state.pose.slice(16), mirrored, 'joint 1 is bindMatrixInverse * bone * boneInverse * bindMatrix, mirrored');
    nearAll(state.pose.slice(0, 16), new THREE.Matrix4().toArray(), 'joint 0 stays at its bind pose');
    assert.equal(state.poses, 2, 'one pose per render');

    scene.remove(mesh);
    renderer.render(scene, camera);
    assert.equal(abi.skins.size, 0, 'a removed SkinnedMesh ends its skin');
});

test('morph targets upload as mirrored offsets and their weights are written when they change', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const geometry = new THREE.PlaneGeometry();
    const target = geometry.attributes.position.clone();
    for (let i = 0; i < target.count; ++i) target.setXYZ(i, target.getX(i) + 1, target.getY(i), 1);
    geometry.morphAttributes.position = [target];
    const mesh = new THREE.Mesh(geometry, new THREE.MeshStandardMaterial());
    mesh.morphTargetInfluences[0] = 0.25;
    scene.add(mesh);
    const camera = new THREE.PerspectiveCamera();
    renderer.render(scene, camera);

    const [entity, binding] = [...abi.renderers.entries()][0];
    const [morph] = abi.meshes.get(binding.mesh).morphs;
    nearAll(morph.positions, Array(4).fill([-1, 0, 1]).flat(), 'an absolute target becomes its mirrored offset from the base');
    assert.deepEqual(abi.morphWeights.get(entity), [0.25]);

    abi.calls.length = 0;
    renderer.render(scene, camera);
    assert.equal(abi.calls.filter((c) => c.startsWith('ge_entity_set_morph_weights')).length, 0, 'unchanged weights are not written');
    mesh.morphTargetInfluences[0] = 0.75;
    renderer.render(scene, camera);
    assert.deepEqual(abi.morphWeights.get(entity), [0.75]);

    const relative = new THREE.PlaneGeometry();
    relative.morphTargetsRelative = true;
    relative.morphAttributes.position = [new THREE.Float32BufferAttribute(Array(4).fill([1, 0, 0]).flat(), 3)];
    mesh.geometry = relative;
    renderer.render(scene, camera);
    const [relativeMorph] = abi.meshes.get(abi.renderers.get(entity).mesh).morphs;
    nearAll(relativeMorph.positions, Array(4).fill([-1, 0, 0]).flat(), 'a relative target uploads its offsets mirrored');
});

test('packed surface channels stay linear when the same image supplies sRGB color', async () => {
    const { abi, renderer } = await startRenderer();
    const map = dataTexture(1, 1, [72, 131, 196, 255], { colorSpace: THREE.SRGBColorSpace });
    const { scene, camera } = texturedScene(new THREE.MeshStandardMaterial({
        map, normalMap: map, aoMap: map, metalnessMap: map, roughnessMap: map,
    }));
    renderer.render(scene, camera);
    const [slots] = abi.slots.values();
    const image = slot => abi.textures.get(slots[slot].texture);
    assert.equal(image(0).srgb, 1);
    assert.equal(image(1).usage, 1);
    assert.equal(image(2).srgb, 0);
    assert.equal(image(2).usage, 0);
    assert.equal(slots[2].texture, slots[4].texture);
    assert.deepEqual(image(2).rgba, [72, 131, 196, 255]);
    map.dispose();
    assert.equal(abi.textures.size, 0);
});

test('fallback names missing texture uniforms so a custom surface cannot silently lose its scans', async () => {
    const { renderer } = await startRenderer();
    const rock = dataTexture(1, 1, [72, 131, 196, 255]);
    const { scene, camera } = texturedScene(new THREE.ShaderMaterial({
        uniforms: { cliffScan: { value: rock }, soilScan: { value: rock }, slope: { value: 1 } },
    }));
    const warnings = [];
    const warn = console.warn;
    console.warn = message => warnings.push(message);
    try {
        renderer.render(scene, camera);
        renderer.render(scene, camera);
    } finally {
        console.warn = warn;
    }
    const missing = warnings.filter(message => message.includes('cliffScan'));
    assert.equal(missing.length, 1);
    assert.match(missing[0], /soilScan/);
    assert.doesNotMatch(missing[0], /slope/);
});
