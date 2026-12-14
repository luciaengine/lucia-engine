// LuciaRenderer's views over the stub engine: what each render records (its camera, the canvas or
// a render target, the rects and the clear), one engine frame per JS task, and render targets as
// engine render targets that a material samples.

import assert from 'node:assert/strict';
import test from 'node:test';
import * as THREE from 'three';
import { LuciaRenderer } from '../dist/src/three/lucia-renderer.js';
import { startEngine } from '../dist/test/harness.js';

/** An 800 x 600 CSS-pixel canvas with a 1600 x 1200 drawing buffer. */
function canvas() {
    return { id: '', clientWidth: 800, clientHeight: 600, width: 1600, height: 1200, style: {} };
}

async function startRenderer() {
    const started = await startEngine({ canvas: canvas() });
    const renderer = new LuciaRenderer({ engine: started.engine });
    return { ...started, renderer };
}

function ticks(abi) {
    return abi.calls.filter((call) => call === 'ge_tick').length;
}

/** A scene with one cube that `map` textures. */
function cubeScene(map = null) {
    const scene = new THREE.Scene();
    scene.add(new THREE.Mesh(new THREE.BoxGeometry(), new THREE.MeshBasicMaterial({ map })));
    return scene;
}

/** Runs `body` with each console.warn message collected. */
function warnings(body) {
    const messages = [];
    const warn = console.warn;
    console.warn = (message) => messages.push(String(message));
    try {
        body();
    } finally {
        console.warn = warn;
    }
    return messages;
}

test('the renders of one task record views in order, with canvas rects from the top, and run one engine frame', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = cubeScene();
    const left = new THREE.PerspectiveCamera(50, 1, 0.1, 100);
    const right = new THREE.PerspectiveCamera(50, 1, 0.1, 100);

    renderer.setScissorTest(true);
    renderer.setViewport(0, 100, 400, 300);
    renderer.setScissor(0, 100, 400, 300);
    renderer.render(scene, left);
    renderer.setViewport(400, 0, 400, 600);
    renderer.setScissor(400, 0, 400, 600);
    renderer.render(scene, right);
    assert.equal(ticks(abi), 0, 'a render does not tick');
    assert.equal(abi.frameViews.length, 0, 'the views go to the engine when the task ends');
    await Promise.resolve();

    assert.equal(ticks(abi), 1, 'one engine frame for the task');
    assert.equal(renderer.info.render.frame, 1);
    const [first, second] = abi.frames[0];
    assert.equal(first.target, 0);
    assert.deepEqual(first.viewport, [0, 1200 - 200 - 600, 800, 600], 'y from the bottom becomes y from the top, in drawing-buffer pixels');
    assert.deepEqual(first.scissor, [0, 400, 800, 600]);
    assert.deepEqual(second.viewport, [800, 0, 800, 1200]);
    assert.notEqual(first.camera, second.camera, 'each three.js camera draws through an engine camera of its own');
    assert.equal(first.camera, renderer.lucia.scene.camera.engineId, 'the first camera takes the scene camera');
    assert.ok(first.clears && second.clears, 'autoClear clears each render');
});

test('a whole-canvas render records the whole drawing buffer with no scissor', async () => {
    const { abi, renderer } = await startRenderer();
    renderer.render(cubeScene(), new THREE.PerspectiveCamera());
    await Promise.resolve();
    assert.deepEqual(abi.frames[0].map((view) => [view.viewport, view.scissor]), [[[0, 0, 1600, 1200], [0, 0, 0, 0]]]);
});

test('the animation loop sends its views when its callback returns', async () => {
    const { abi, renderer } = await startRenderer();
    const frames = [];
    globalThis.requestAnimationFrame = (callback) => frames.push(callback);
    globalThis.cancelAnimationFrame = () => {};
    try {
        const scene = cubeScene();
        const camera = new THREE.PerspectiveCamera();
        renderer.setAnimationLoop(() => renderer.render(scene, camera));
        await renderer.init();
        await Promise.resolve();
        frames.shift()(16);
        assert.equal(ticks(abi), 1, 'the frame runs before the callback\'s task ends');
        await Promise.resolve();
        assert.equal(ticks(abi), 1, 'and only once');
    } finally {
        renderer.setAnimationLoop(null);
        delete globalThis.requestAnimationFrame;
        delete globalThis.cancelAnimationFrame;
    }
});

test('the clear follows autoClear, clear() and the background color', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = cubeScene();
    const camera = new THREE.PerspectiveCamera();
    renderer.setClearColor(new THREE.Color(0.25, 0.5, 0.75), 0.5);
    renderer.render(scene, camera);
    renderer.autoClear = false;
    renderer.render(scene, camera);
    renderer.clear();
    renderer.render(scene, camera);
    scene.background = new THREE.Color(1, 0, 0);
    renderer.autoClear = true;
    renderer.render(scene, camera);
    await Promise.resolve();
    const views = abi.frames[0];
    assert.deepEqual(views.map((view) => view.clears), [true, false, true, true]);
    assert.deepEqual(views[0].clear, [0.25, 0.5, 0.75, 0.5], 'the clear color and alpha');
    assert.deepEqual(views[3].clear, [1, 0, 0, 1], 'a background color clears opaque');
});

test('PMREMGenerator records no view and runs no frame', async () => {
    const { abi, renderer } = await startRenderer();
    const pmrem = new THREE.PMREMGenerator(renderer);
    const data = new Uint8Array(16 * 8 * 4).fill(128);
    const source = new THREE.DataTexture(data, 16, 8);
    source.mapping = THREE.EquirectangularReflectionMapping;
    source.needsUpdate = true;
    pmrem.fromEquirectangular(source);
    pmrem.dispose();
    await Promise.resolve();
    assert.equal(abi.calls.filter((call) => call.startsWith('ge_frame_view')).length, 0);
    assert.equal(ticks(abi), 0);
});

test('a render into a target writes an engine render target that a later view samples through a material', async () => {
    const { abi, renderer } = await startRenderer();
    const target = new THREE.WebGLRenderTarget(64, 32, { samples: 2, type: THREE.HalfFloatType });
    const scene = cubeScene(target.texture);
    const camera = new THREE.PerspectiveCamera();

    renderer.setRenderTarget(target);
    renderer.render(scene, camera);
    renderer.setRenderTarget(null);
    renderer.render(scene, camera);
    await Promise.resolve();

    const [handle] = [...abi.textures].find(([, texture]) => texture.renderTarget) ?? [];
    assert.ok(handle, 'the render target is an engine render target');
    const made = abi.textures.get(handle);
    assert.deepEqual([made.width, made.height, made.format], [64, 32, 1], 'its size, and half floats for HalfFloatType');
    const [intoTarget, intoCanvas] = abi.frames[0];
    assert.equal(intoTarget.target, handle);
    assert.deepEqual(intoTarget.viewport, [0, 0, 64, 32], 'a target rect passes unchanged: row 0 is the bottom');
    assert.equal(intoTarget.samples, 4, 'multisampling is 4x');
    assert.equal(intoCanvas.target, 0);
    const material = [...abi.slots.values()][0];
    assert.equal(material[0]?.texture, handle, 'the map binds the engine render target');
});

test('setSize resizes the engine render target in place, and dispose releases it', async () => {
    const { abi, renderer } = await startRenderer();
    const target = new THREE.WebGLRenderTarget(64, 64);
    const scene = cubeScene(target.texture);
    renderer.setRenderTarget(target);
    renderer.render(scene, new THREE.PerspectiveCamera());
    renderer.setRenderTarget(null);
    await Promise.resolve();
    const [handle] = [...abi.textures.keys()];

    target.setSize(128, 32);
    assert.deepEqual([abi.textures.get(handle).width, abi.textures.get(handle).height], [128, 32], 'the same handle at the new size');
    target.dispose();
    assert.equal(abi.textures.has(handle), false, 'dispose releases it');
    assert.equal([...abi.slots.values()][0][0], undefined, 'and its slot returns to the default');
});

test('a second scene in one task is skipped with a warning', async () => {
    const { abi, renderer } = await startRenderer();
    const camera = new THREE.PerspectiveCamera();
    const messages = warnings(() => {
        renderer.render(cubeScene(), camera);
        renderer.render(cubeScene(), camera);
    });
    await Promise.resolve();
    assert.equal(abi.frames[0].length, 1);
    assert.match(messages.join('\n'), /second scene in one frame is skipped/);
});

test('a render with no clear over an earlier render of the task warns once; side by side it does not', async () => {
    const { renderer } = await startRenderer();
    const scene = cubeScene();
    const camera = new THREE.PerspectiveCamera(50, 1, 0.1, 100);
    renderer.autoClear = false;
    const sideBySide = warnings(() => {
        renderer.setViewport(0, 0, 400, 600);
        renderer.render(scene, camera);
        renderer.setViewport(400, 0, 400, 600);
        renderer.render(scene, camera);
    });
    assert.deepEqual(sideBySide, [], 'views that write no pixel in common do not overlap');
    await Promise.resolve();
    const over = warnings(() => {
        renderer.setViewport(0, 0, 800, 600);
        renderer.render(scene, camera);
        renderer.setViewport(100, 100, 200, 200);
        renderer.render(scene, camera);
        renderer.render(scene, camera);
    });
    assert.equal(over.length, 1);
    assert.match(over[0], /autoClear = false/);
});

test('the engine camera of a three.js camera that no frame draws for 60 frames goes', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = cubeScene();
    const main = new THREE.PerspectiveCamera();
    const other = new THREE.PerspectiveCamera();
    renderer.render(scene, main);
    renderer.render(scene, other);
    await Promise.resolve();
    const otherEntity = abi.frames[0][1].camera;
    for (let frame = 1; frame < 60; ++frame) {
        renderer.render(scene, main);
        await Promise.resolve();
    }
    // The stub's world, by entity id.
    const alive = (entity) => abi.m_World.has(entity);
    assert.ok(alive(otherEntity), 'kept for 59 frames');
    renderer.render(scene, main);
    await Promise.resolve();
    assert.equal(alive(otherEntity), false, 'gone at the 60th');
    assert.ok(alive(abi.frames[60][0].camera), 'the scene camera stays');
});

test('a camera the scene never adopts moves when the page moves it', async () => {
    const { abi, renderer } = await startRenderer();
    const camera = new THREE.PerspectiveCamera();
    camera.position.set(3, 0, -2);
    renderer.render(cubeScene(), camera);
    await Promise.resolve();
    // The engine mirrors X: a three.js world position becomes a left-handed engine position.
    assert.deepEqual(abi.transformPosition(abi.frames[0][0].camera), [-3, 0, -2],
        'a camera outside the scene still moves: the bridge updates its world matrix');
});

test('a render target with the scissor test on records its scissor', async () => {
    const { abi, renderer } = await startRenderer();
    const target = new THREE.WebGLRenderTarget(64, 64);
    target.scissorTest = true;
    target.scissor.set(10, 20, 30, 40);
    renderer.setRenderTarget(target);
    renderer.render(cubeScene(), new THREE.PerspectiveCamera());
    await Promise.resolve();
    assert.deepEqual(abi.frames[0][0].scissor, [10, 20, 30, 40]);
});

test('a render into a cube target is skipped with one warning', async () => {
    const { abi, renderer } = await startRenderer();
    const cube = new THREE.WebGLCubeRenderTarget(64);
    const messages = warnings(() => {
        renderer.setRenderTarget(cube);
        renderer.render(cubeScene(), new THREE.PerspectiveCamera());
        renderer.render(cubeScene(), new THREE.PerspectiveCamera());
    });
    await Promise.resolve();
    assert.equal(abi.calls.filter((call) => call.startsWith('ge_frame_view')).length, 0, 'no view is recorded');
    assert.equal(ticks(abi), 0, 'and the task runs no frame');
    assert.equal(messages.length, 1, 'the warning comes once');
    assert.match(messages[0], /CubeCamera/);
});

test('getCurrentViewport writes drawing-buffer pixels, not CSS pixels', async () => {
    const { renderer } = await startRenderer();
    const view = new THREE.Vector4();
    renderer.getCurrentViewport(view);
    assert.deepEqual([view.x, view.y, view.z, view.w], [0, 0, 1600, 1200], 'the whole canvas is the drawing buffer');
    renderer.setViewport(0, 100, 400, 300);
    renderer.getCurrentViewport(view);
    assert.deepEqual([view.x, view.y, view.z, view.w], [0, 200, 800, 600], 'CSS pixels become drawing-buffer pixels');
});

test('setClearColor with an sRGB hex clears to the linear color', async () => {
    const { abi, renderer } = await startRenderer();
    renderer.setClearColor(0x808080);
    renderer.render(cubeScene(), new THREE.PerspectiveCamera());
    await Promise.resolve();
    const [clear] = abi.frames[0];
    for (const channel of clear.clear.slice(0, 3))
        assert.ok(Math.abs(channel - 0.21586) < 1e-3, `channel ${channel} is not the linear 0x808080`);
    assert.equal(clear.clear[3], 1);
});

test('more than 64 renders in one task warn once', async () => {
    const { abi, renderer } = await startRenderer();
    const scene = cubeScene();
    const camera = new THREE.PerspectiveCamera();
    const messages = warnings(() => {
        for (let render = 0; render < 65; ++render) renderer.render(scene, camera);
    });
    await Promise.resolve();
    assert.equal(abi.frames[0].length, 65, 'every render is still a view');
    assert.equal(messages.length, 1);
    assert.match(messages[0], /more than 64 renders/);
});

test('a target disposed in the task that rendered it loses only its view', async () => {
    const { abi, renderer } = await startRenderer();
    const target = new THREE.WebGLRenderTarget(64, 64);
    const scene = cubeScene();
    const camera = new THREE.PerspectiveCamera();
    const messages = [];
    const warn = console.warn;
    console.warn = (message) => messages.push(String(message));
    try
    {
        renderer.setRenderTarget(target);
        renderer.render(scene, camera);
        renderer.setRenderTarget(null);
        renderer.render(scene, camera);
        target.dispose();
        await Promise.resolve();
    }
    finally
    {
        console.warn = warn;
    }
    assert.equal(ticks(abi), 1, 'the task still runs its engine frame');
    assert.equal(abi.frames[0].length, 1, 'the canvas view is sent');
    assert.equal(abi.frames[0][0].target, 0);
    assert.match(messages.join('\n'), /not a live render target handle/, 'the warning names the refused view');
    renderer.render(scene, camera);
    await Promise.resolve();
    assert.equal(ticks(abi), 2, 'the renderer keeps working');
});
