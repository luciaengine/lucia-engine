// LuciaRenderer's environment and background over the stub engine: the Skybox fields each
// combination writes, the uploaded image, the CubeTexture conversion, PMREMGenerator's results
// and the warnings for what the engine cannot draw.

import assert from 'node:assert/strict';
import test from 'node:test';
import * as THREE from 'three';
import { equirectFromCube } from '../dist/src/three/cube-equirect.js';
import { LuciaRenderer } from '../dist/src/three/lucia-renderer.js';
import { pageTextureGuid } from '../dist/src/three/texture-cache.js';
import { startEngine } from '../dist/test/harness.js';

const Skybox = { name: 'Skybox' };
const kTolerance = 1e-4;

function near(actual, expected, message) {
    assert.ok(Math.abs(actual - expected) <= kTolerance, `${message}: ${actual} vs ${expected}`);
}

async function startRenderer() {
    const started = await startEngine();
    return { ...started, renderer: new LuciaRenderer({ engine: started.engine }) };
}

/** A float equirectangular DataTexture of `width` x `height` whose texel i holds (i, 0, 0, 1). */
function equirect(width = 4, height = 2, mapping = THREE.EquirectangularReflectionMapping) {
    const data = new Float32Array(width * height * 4);
    for (let i = 0; i < width * height; ++i) data.set([i, 0, 0, 1], i * 4);
    const texture = new THREE.DataTexture(data, width, height, THREE.RGBAFormat, THREE.FloatType);
    texture.mapping = mapping;
    texture.needsUpdate = true;
    return texture;
}

/** The Skybox of the sky entity, and the GUID of each engine texture by handle. */
function skyOf(engine, abi) {
    const box = engine.scene.sky.entity.get(Skybox);
    const guids = new Map([...abi.textures.keys()].map((handle) => [pageTextureGuid(handle), handle]));
    return { box, guids };
}

/** Runs `body` and returns the warnings it printed. */
function warningsOf(body) {
    const warnings = [];
    const warn = console.warn;
    console.warn = (message) => warnings.push(message);
    try {
        body();
    } finally {
        console.warn = warn;
    }
    return warnings;
}

test('a page texture GUID is the one the engine derives for it', () => {
    // GUID::Derive(GUID::Null(), "web/page-texture/{handle}"), printed by the engine's GUID.cpp.
    assert.equal(pageTextureGuid(1), '69f5d83b-2149-43ec-af83-6600a91061a7');
    assert.equal(pageTextureGuid(7), 'cff8d83b-214b-43ec-99e7-b05ca7eddbca');
});

test('an equirectangular environment lights the scene through a Skybox; the clear color stays the background', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    const environment = equirect();
    environment.image.data[0] = 70000;
    scene.environment = environment;
    scene.environmentIntensity = 0.5;
    scene.environmentRotation.y = Math.PI / 2;
    renderer.setClearColor(new THREE.Color(0.25, 0.5, 0.75));
    renderer.render(scene, new THREE.PerspectiveCamera());

    const [[handle, texture]] = abi.textures;
    assert.deepEqual([texture.width, texture.height, texture.format, texture.srgb, texture.mips], [4, 2, 1, 0, 1],
        'float data uploads as linear half floats with mips');
    const halves = new Uint16Array(Uint8Array.from(texture.rgba).buffer);
    assert.deepEqual([halves[0], halves[4 * 4]], [0x4400, 0x7bff], 'flipY false: the last row comes first, and 70000 clamps to 65504');
    const { box } = skyOf(engine, abi);
    assert.equal(box.hdriAssetGuid, pageTextureGuid(handle));
    assert.deepEqual([box.hdriIntensity, box.iblIntensity, box.iblLowerHemisphereDarkness], [1, 0.5, 0]);
    near(box.rotationDegrees, -90, 'a three.js turn about Y is the opposite engine turn');
    assert.equal(box.backdrop, 'Color');
    assert.deepEqual([box.backdropColor.r, box.backdropColor.g, box.backdropColor.b], [0.25, 0.5, 0.75]);

    scene.environment = null;
    renderer.render(scene, new THREE.PerspectiveCamera());
    assert.equal(engine.scene.sky.entity.get(Skybox), undefined, 'without an image the sky is the gradient again');
});

test('a background image alone draws as the HDRI and lights nothing', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.background = equirect();
    scene.backgroundIntensity = 2;
    scene.backgroundRotation.y = -Math.PI;
    renderer.render(scene, new THREE.PerspectiveCamera());
    const { box, guids } = skyOf(engine, abi);
    assert.ok(guids.has(box.hdriAssetGuid));
    assert.deepEqual([box.iblIntensity, box.backdrop, box.backdropIntensity, box.backdropAssetGuid], [0, 'Hdri', 2, '']);
    near(box.rotationDegrees, 180, 'the background turn');
});

test('one image as environment and background uploads once and draws as the HDRI', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.environment = scene.background = equirect();
    renderer.render(scene, new THREE.PerspectiveCamera());
    assert.equal(abi.textures.size, 1);
    const { box } = skyOf(engine, abi);
    assert.deepEqual([box.backdrop, box.backdropAssetGuid, box.iblIntensity], ['Hdri', '', 1]);
});

test('backgroundBlurriness blurs a background that is the environment; another image warns once and draws sharp', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.environment = scene.background = equirect();
    scene.backgroundBlurriness = 0.4;
    renderer.render(scene, new THREE.PerspectiveCamera());
    near(skyOf(engine, abi).box.backdropBlur, 0.4, 'the blur of the environment background');
    scene.background = equirect(8, 4);
    const warnings = warningsOf(() => {
        renderer.render(scene, new THREE.PerspectiveCamera());
        renderer.render(scene, new THREE.PerspectiveCamera());
    });
    assert.equal(skyOf(engine, abi).box.backdropBlur, 0, 'another image draws sharp');
    assert.equal(warnings.filter((message) => message.includes('backgroundBlurriness')).length, 1);
});

test('a background other than the environment draws as the Image backdrop at its own turn', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.environment = equirect();
    scene.background = equirect(8, 4);
    scene.backgroundRotation.y = Math.PI / 4;
    renderer.render(scene, new THREE.PerspectiveCamera());
    assert.equal(abi.textures.size, 2);
    const { box, guids } = skyOf(engine, abi);
    assert.equal(abi.textures.get(guids.get(box.hdriAssetGuid)).width, 4, 'the environment is the HDRI');
    assert.equal(box.backdrop, 'Image');
    assert.equal(abi.textures.get(guids.get(box.backdropAssetGuid)).width, 8, 'the background is the image');
    near(box.backdropRotationDegrees, -45, 'the background turn');
    near(box.rotationDegrees, 0, 'the environment turn');
});

test('a color background with an environment draws the color at intensity 1', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.environment = equirect();
    scene.background = new THREE.Color(0.1, 0.2, 0.3);
    scene.backgroundIntensity = 4;
    renderer.render(scene, new THREE.PerspectiveCamera());
    const { box } = skyOf(engine, abi);
    assert.deepEqual([box.backdrop, box.backdropIntensity], ['Color', 1]);
    near(box.backdropColor.b, 0.3, 'the color, scene-linear');
});

test('a CubeTexture background uploads as one 4N x 2N equirectangular image', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const faces = Array.from({ length: 6 }, () => new THREE.DataTexture(new Uint8Array(2 * 2 * 4).fill(255), 2, 2));
    const cube = new THREE.CubeTexture(faces);
    cube.needsUpdate = true;
    const scene = new THREE.Scene();
    scene.background = cube;
    renderer.render(scene, new THREE.PerspectiveCamera());
    const [[handle, texture]] = abi.textures;
    assert.deepEqual([texture.width, texture.height, texture.format], [8, 4, 0]);
    const { box } = skyOf(engine, abi);
    assert.deepEqual([box.hdriAssetGuid, box.backdrop], [pageTextureGuid(handle), 'Hdri']);
});

test('each cube face fills the directions in which three.js shows it', () => {
    const size = 8;
    // Face f is (f, 0, 0), but the top left quarter of the +Z face is (6, 0, 0) and its top right quarter (7, 0, 0).
    const faces = Array.from({ length: 6 }, (_, face) => {
        const rgba = new Uint8Array(size * size * 4);
        for (let y = 0; y < size; ++y) {
            for (let x = 0; x < size; ++x) {
                const marked = face === 4 && y < size / 2 ? (x < size / 2 ? 6 : 7) : 0;
                rgba.set([marked || face, 0, 0, 255], (y * size + x) * 4);
            }
        }
        return { width: size, height: size, format: 0, rgba };
    });
    const image = equirectFromCube(faces, false);
    // The engine direction of a three.js direction t is (-t.x, t.y, t.z); the image's u and v follow it.
    const valueAt = (t) => {
        const [x, y, z] = [-t[0], t[1], t[2]];
        const length = Math.hypot(x, y, z);
        const u = Math.atan2(z, -x) / (2 * Math.PI) + 0.5;
        const v = Math.acos(y / length) / Math.PI;
        const column = Math.min(image.width - 1, Math.floor(u * image.width));
        const row = Math.min(image.height - 1, Math.floor(v * image.height));
        return image.rgba[(row * image.width + column) * 4];
    };
    // three.js samples a CubeTexture at (-t.x, t.y, t.z): its +X shows the nx face.
    assert.equal(valueAt([1, 0, 0]), 1, 'three.js +X shows nx');
    assert.equal(valueAt([-1, 0, 0]), 0, 'three.js -X shows px');
    assert.equal(valueAt([0, 1, 0]), 2, 'three.js +Y shows py');
    assert.equal(valueAt([0, -1, 0]), 3, 'three.js -Y shows ny');
    assert.equal(valueAt([0, 0, -1]), 5, 'three.js -Z shows nz');
    assert.equal(valueAt([0.4, 0.4, 1]), 6, 'up and toward three.js +X, +Z shows the top left of pz');
    assert.equal(valueAt([-0.4, 0.4, 1]), 7, 'up and toward three.js -X, +Z shows the top right of pz');
    assert.equal(valueAt([0, -0.4, 1]), 4, 'turned down, +Z shows the bottom of pz');
});

test('PMREMGenerator draws nothing and ticks nothing; its result lights with its source image', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const source = equirect(64, 32);
    const pmrem = new THREE.PMREMGenerator(renderer);
    const ticks = abi.calls.filter((call) => call === 'ge_tick').length;
    const result = pmrem.fromEquirectangular(source).texture;
    pmrem.dispose();
    assert.equal(abi.calls.filter((call) => call === 'ge_tick').length, ticks, 'no render into a target ticks the engine');
    assert.equal(renderer.getRenderTarget(), null, 'PMREMGenerator restores the target');
    assert.equal(abi.textures.size, 0, 'nothing uploads until the result is used');

    const scene = new THREE.Scene();
    scene.environment = result;
    renderer.render(scene, new THREE.PerspectiveCamera());
    const [[handle, texture]] = abi.textures;
    assert.equal(texture.width, 64, 'the source image uploads');
    assert.equal(engine.scene.sky.entity.get(Skybox).hdriAssetGuid, pageTextureGuid(handle));
});

test('a PMREMGenerator.fromScene result warns once and lights nothing', async () => {
    const { engine, renderer } = await startRenderer();
    const pmrem = new THREE.PMREMGenerator(renderer);
    const scene = new THREE.Scene();
    scene.environment = pmrem.fromScene(new THREE.Scene()).texture;
    const warnings = warningsOf(() => {
        renderer.render(scene, new THREE.PerspectiveCamera());
        renderer.render(scene, new THREE.PerspectiveCamera());
    });
    assert.deepEqual(warnings.filter((message) => message.includes('fromScene')).length, 1);
    assert.equal(engine.scene.sky.entity.get(Skybox), undefined);
});

test('without scene.environment, one shared material.envMap lights the scene; different ones warn', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const envMap = equirect();
    const scene = new THREE.Scene();
    const material = new THREE.MeshStandardMaterial({ envMap, envMapIntensity: 0.25 });
    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), material), new THREE.Mesh(new THREE.BoxGeometry(), material));
    const promoted = warningsOf(() => renderer.render(scene, new THREE.PerspectiveCamera()));
    assert.ok(promoted.some((message) => message.includes('material.envMap lights the whole scene')));
    const { box, guids } = skyOf(engine, abi);
    assert.ok(guids.has(box.hdriAssetGuid));
    assert.equal(box.iblIntensity, 0.25, 'the envMapIntensity');

    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), new THREE.MeshStandardMaterial({ envMap: equirect() })));
    const different = warningsOf(() => renderer.render(scene, new THREE.PerspectiveCamera()));
    assert.ok(different.some((message) => message.includes('different envMaps')));
    assert.equal(engine.scene.sky.entity.get(Skybox), undefined, 'no envMap is drawn');
});

test('an X or Z turn of the environment warns once and is ignored', async () => {
    const { abi, engine, renderer } = await startRenderer();
    const scene = new THREE.Scene();
    scene.environment = equirect();
    scene.environmentRotation.set(0.3, 0.5, 0.2);
    const warnings = warningsOf(() => {
        renderer.render(scene, new THREE.PerspectiveCamera());
        renderer.render(scene, new THREE.PerspectiveCamera());
    });
    assert.equal(warnings.filter((message) => message.includes('X and Z rotation')).length, 1);
    near(skyOf(engine, abi).box.rotationDegrees, (-0.5 * 180) / Math.PI, 'only Y applies');
});
