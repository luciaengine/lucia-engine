import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import test from 'node:test';
import {
  attachLuciaOptimizeThree,
  classifyGpu,
  createFrameLoop,
  createGovernor,
  createLuciaQualityLadder,
  createShadowCache,
  defaultLadder,
  readOverrides,
  shortGpuName,
  startIndexForTier,
} from '../web/index.mjs';

const pkgRoot = join(dirname(fileURLToPath(import.meta.url)), '..');

function fakeRaf(hz = 60) {
  let t = 0;
  let queue = [];
  let id = 0;
  return {
    raf: (fn) => {
      queue.push({ fn, id: ++id });
      return id;
    },
    caf: (targetId) => {
      queue = queue.filter((entry) => entry.id !== targetId);
    },
    clock: () => t,
    run(ms) {
      const end = t + ms;
      while (t < end) {
        t += 1000 / hz;
        const batch = queue;
        queue = [];
        for (const entry of batch) entry.fn(t);
      }
    },
  };
}

function makeMockCanvas() {
  const listeners = new Map();
  return {
    width: 1280,
    height: 720,
    clientWidth: 1280,
    clientHeight: 720,
    addEventListener(type, fn) {
      if (!listeners.has(type)) listeners.set(type, new Set());
      listeners.get(type).add(fn);
    },
    removeEventListener(type, fn) {
      listeners.get(type)?.delete(fn);
    },
    emit(type, event = {}) {
      let prevented = false;
      const ev = { ...event, preventDefault() { prevented = true; } };
      for (const fn of listeners.get(type) ?? []) fn(ev);
      return prevented;
    },
    listenerCount(type) {
      return listeners.get(type)?.size ?? 0;
    },
  };
}

function makeMatrix(x = 0) {
  const elements = new Float32Array(16);
  elements[0] = 1;
  elements[5] = 1;
  elements[10] = 1;
  elements[15] = 1;
  elements[12] = x;
  return { elements };
}

function makeMockScene() {
  const caster = {
    id: 2,
    visible: true,
    isMesh: true,
    castShadow: true,
    matrixWorld: makeMatrix(0),
    geometry: {
      id: 10,
      attributes: { position: { version: 1 } },
      index: { version: 1 },
      drawRange: { start: 0, count: 36 },
    },
    material: { id: 20, version: 1, visible: true },
    children: [],
  };
  const light = {
    id: 1,
    visible: true,
    isLight: true,
    castShadow: true,
    matrixWorld: makeMatrix(5),
    target: { matrixWorld: makeMatrix(0) },
    shadow: {
      mapSize: {
        x: 2048,
        y: 2048,
        set(nx, ny) {
          this.x = nx;
          this.y = ny;
        },
      },
      map: { disposed: false, dispose() { this.disposed = true; } },
      bias: -0.0005,
      normalBias: 0.02,
      radius: 1,
      camera: { left: -10, right: 10, top: 10, bottom: -10, near: 0.1, far: 50 },
    },
    children: [],
  };
  const scene = {
    id: 0,
    visible: true,
    children: [light, caster],
    updateMatrixWorld() {},
    traverse(fn) {
      const visit = (node) => {
        fn(node);
        for (const child of node.children ?? []) visit(child);
      };
      visit(scene);
    },
  };
  return { scene, light, caster };
}

function makeMockRenderer(canvas) {
  let dpr = 1;
  let size = { w: canvas.clientWidth, h: canvas.clientHeight };
  let disposed = false;
  const info = {
    autoReset: true,
    render: { calls: 4, triangles: 1200 },
    memory: { geometries: 1, textures: 2 },
    programs: [{}],
    reset() {},
  };
  return {
    domElement: canvas,
    info,
    shadowMap: { enabled: true, autoUpdate: true, needsUpdate: false },
    getContext: () => null,
    getPixelRatio: () => dpr,
    setPixelRatio(next) {
      dpr = next;
    },
    setSize(w, h) {
      size = { w, h };
      canvas.width = Math.round(w * dpr);
      canvas.height = Math.round(h * dpr);
    },
    getSize: () => size,
    render() {},
    dispose() {
      disposed = true;
    },
    get disposed() {
      return disposed;
    },
  };
}

test('package metadata, license, upstream docs, and preview assets match conventions', () => {
  const manifest = JSON.parse(readFileSync(join(pkgRoot, 'package.json'), 'utf8'));
  assert.equal(manifest.name, 'optimize-three');
  assert.equal(manifest.enabledByDefault, true);
  assert.equal(manifest.upstream?.url, 'https://github.com/maxliebscher/optimize-three.git');
  assert.match(manifest.upstream?.commit ?? '', /^[0-9a-f]{40}$/);
  assert.ok(existsSync(join(pkgRoot, manifest.icon)), 'icon file exists');
  assert.ok(existsSync(join(pkgRoot, manifest.screenshot)), 'screenshot file exists');
  assert.ok(existsSync(join(pkgRoot, 'Licenses', 'LICENSE.txt')), 'package license exists');
  assert.ok(existsSync(join(pkgRoot, 'UPSTREAM.md')), 'UPSTREAM.md exists');

  const expectedUpstream = [
    'frame-loop.js',
    'gpu-hint.js',
    'gpu-profile.js',
    'gpu-timer.js',
    'index.js',
    'lifecycle.js',
    'perf-hud.js',
    'quality.js',
    'renderer.js',
    'shadow-cache.js',
    'warmup.js',
    'README.md',
    'LICENSE.txt',
  ];
  for (const name of expectedUpstream) {
    assert.ok(existsSync(join(pkgRoot, 'upstream', name)), `upstream/${name} exists`);
  }
  const upstreamLicense = readFileSync(join(pkgRoot, 'upstream', 'LICENSE.txt'), 'utf8');
  const pkgLicense = readFileSync(join(pkgRoot, 'Licenses', 'LICENSE.txt'), 'utf8');
  assert.equal(pkgLicense, upstreamLicense);
  assert.match(pkgLicense, /MIT License/);
});

test('classifyGpu, shortGpuName, and readOverrides classify real-world inputs', () => {
  assert.equal(classifyGpu('ANGLE (Intel, Intel(R) Arc(TM) Graphics (0x00007D55) Direct3D11 vs_5_0 ps_5_0, D3D11)').gpuClass, 'integrated');
  assert.equal(classifyGpu('ANGLE (Intel, Intel(R) Arc(TM) A770 Graphics (0x000056A0) Direct3D11 vs_5_0 ps_5_0, D3D11)').gpuClass, 'discrete');
  assert.equal(classifyGpu('ANGLE (NVIDIA, NVIDIA GeForce RTX 3080 Laptop GPU (0x0000249C) Direct3D11 vs_5_0 ps_5_0, D3D11)').tier, 'high');
  assert.equal(classifyGpu('ANGLE (Apple, ANGLE Metal Renderer: Apple M2, Unspecified Version)').tier, 'mid');
  assert.equal(classifyGpu('ANGLE (Google, Vulkan 1.3.0 (SwiftShader Device (Subzero) (0x0000C0DE)), SwiftShader driver)').gpuClass, 'software');
  assert.equal(shortGpuName('ANGLE (Apple, ANGLE Metal Renderer: Apple M2, Unspecified Version)'), 'Apple M2');

  const ov = readOverrides('?q=low&dpr=1.25&fps=30&perf&backend=webgpu&aa=0');
  assert.deepEqual([ov.tier, ov.dpr, ov.fps, ov.perf, ov.backend, ov.aa], ['low', 1.25, 30, true, 'webgpu', false]);
  assert.equal(readOverrides('?q=invalid').tier, null);
});

test('adaptive quality governor steps down under load and climbs back with GPU headroom', () => {
  const levels = defaultLadder({ deviceDpr: 2, maxDpr: 2, minDpr: 0.75 });
  assert.deepEqual(levels.map((l) => l.name), ['ultra', 'high', 'balanced', 'eco', 'low', 'min', 'min@30']);
  assert.equal(startIndexForTier(levels, 'high'), 1);

  const sim = (gov, baseGpuMs, seconds) => {
    for (let i = 0; i < seconds * 60; i++) {
      const level = levels[gov.index];
      const budget = 1000 / (level.fps || 60);
      const gpu = baseGpuMs * level.cost;
      const interval = Math.max(Math.ceil(gpu / 16.667 - 1e-9) * 16.667, budget);
      gov.sample({ interval, cpuMs: 2, gpuMs: gpu });
    }
  };

  const downGov = createGovernor({ levels, start: 1, apply() {} }).init();
  downGov.markReady();
  sim(downGov, 26, 60);
  assert.ok(downGov.index > 1, 'governor must step down when over GPU budget');
  const before = downGov.log.length;
  sim(downGov, 26, 300);
  assert.ok(downGov.log.length - before <= 2, 'governor must settle without ping-ponging');

  const upGov = createGovernor({ levels, start: 4, apply() {} }).init();
  upGov.markReady();
  sim(upGov, 4, 120);
  assert.equal(upGov.index, 1, 'governor must climb back when GPU headroom allows');
});

test('frame loop enforces even vsync pacing, demand sleep, and independent suspend reasons', () => {
  const raf144 = fakeRaf(144);
  const intervals = [];
  const paced = createFrameLoop({
    fps: 30,
    autoVisibility: false,
    raf: raf144.raf,
    caf: raf144.caf,
    clock: raf144.clock,
    render: () => {},
    onFrame: (s) => {
      if (s.interval) intervals.push(s.interval);
    },
  });
  paced.start();
  raf144.run(3000);
  const tail = intervals.slice(20);
  assert.ok(Math.max(...tail) - Math.min(...tail) < 0.5, 'pacing must be even on 144 Hz');

  const raf60 = fakeRaf(60);
  let frames = 0;
  const demand = createFrameLoop({
    mode: 'demand',
    autoVisibility: false,
    raf: raf60.raf,
    caf: raf60.caf,
    clock: raf60.clock,
    render: () => {
      frames++;
      return false;
    },
  });
  demand.start();
  raf60.run(500);
  assert.equal(frames, 1);
  assert.equal(demand.state, 'idle');

  const dts = [];
  const susp = createFrameLoop({
    autoVisibility: false,
    raf: raf60.raf,
    caf: raf60.caf,
    clock: raf60.clock,
    render: (f) => {
      dts.push(f.dt);
    },
  });
  susp.start();
  raf60.run(200);
  susp.suspend('manual');
  susp.suspend('hidden');
  raf60.run(1000);
  const pausedCount = dts.length;
  susp.resume('hidden');
  raf60.run(200);
  assert.equal(dts.length, pausedCount, 'manual pause survives tab visibility change');
  susp.resume('manual');
  raf60.run(100);
  assert.equal(dts[pausedCount], 0, 'first frame after resume has zero dt jump');
});

test('shadow cache skips idle redraws and redraws when casters move or invalidate is called', () => {
  const { scene, caster } = makeMockScene();
  const canvas = makeMockCanvas();
  const renderer = makeMockRenderer(canvas);
  const cache = createShadowCache({ renderer, scene, camera: {} });

  assert.equal(renderer.shadowMap.autoUpdate, false);
  // Upstream shadow-cache forces 2 initial frames (double-buffered warm-up), then skips idle frames.
  assert.equal(cache.update(), true);
  assert.equal(cache.update(), true);
  assert.equal(cache.update(), false, 'third identical frame skips shadow redraw');
  const drawsWhenIdle = cache.renders;

  caster.matrixWorld.elements[12] = 3;
  assert.equal(cache.update(), true, 'moved caster triggers shadow redraw');
  assert.equal(cache.renders, drawsWhenIdle + 1);
  assert.equal(cache.update(), false);

  cache.invalidate();
  assert.equal(cache.update(), true, 'invalidate forces shadow redraw');
  assert.equal(cache.update(), true, 'invalidate forces second warm frame');
  assert.equal(cache.update(), false, 'idle frames skip again after invalidate settles');
});

test('attachLuciaOptimizeThree wires loop, governor, shadow cache, context loss, warmup, and HUD', async () => {
  const { scene, light } = makeMockScene();
  const canvas = makeMockCanvas();
  const renderer = makeMockRenderer(canvas);
  const raf = fakeRaf(60);
  let rendered = 0;
  let warmed = 0;
  let lost = 0;
  let restored = 0;

  const { levels } = createLuciaQualityLadder({ tier: 'high', deviceDpr: 2 });
  assert.equal(levels[0].name, 'ultra');

  const kit = attachLuciaOptimizeThree({
    renderer,
    scene,
    camera: {},
    profile: {
      renderer: 'ANGLE (Apple, ANGLE Metal Renderer: Apple M2, Unspecified Version)',
      gpuClass: 'apple',
      tier: 'mid',
      why: 'Apple M2',
      dpr: 2,
      overrides: readOverrides('?perf'),
    },
    autoVisibility: false,
    lifecycle: false,
    gpuHint: false,
    expose: false,
    raf: raf.raf,
    caf: raf.caf,
    clock: raf.clock,
    contextLoss: {
      onLost: () => { lost++; },
      onRestored: () => { restored++; },
    },
    warmup: async ({ renderer: r, scene: s, camera: c }) => {
      assert.equal(r, renderer);
      assert.equal(s, scene);
      assert.ok(c);
      warmed++;
      return { ms: 1, programs: 1 };
    },
    render: () => {
      rendered++;
    },
  });

  const warmStats = await kit.warmup();
  assert.equal(warmed, 1);
  assert.equal(warmStats.programs, 1);
  assert.equal(renderer.info.autoReset, false, 'HUD enables whole-frame info accumulation');

  // Verify default Lucia shadow resizing applied the starting tier map size.
  assert.equal(light.shadow.mapSize.x, kit.governor.level.shadow);
  assert.equal(canvas.listenerCount('webglcontextlost'), 1);

  kit.start().ready();
  raf.run(500);
  assert.ok(rendered > 20, 'loop rendered frames');
  assert.equal(kit.shadows.renders, 2, 'static scene settles after 2 forced warm shadow renders');
  const stableShadowRenders = kit.shadows.renders;
  raf.run(500);
  assert.equal(kit.shadows.renders, stableShadowRenders, 'idle frames do not redraw shadows');

  // Context loss prevents default, suspends loop, and restore invalidates shadows & resumes.
  const prevented = canvas.emit('webglcontextlost');
  assert.equal(prevented, true);
  assert.equal(lost, 1);
  assert.ok(kit.loop.reasons.includes('context'));
  const beforeRestore = rendered;
  raf.run(300);
  assert.equal(rendered, beforeRestore, 'no frames rendered during lost context');

  canvas.emit('webglcontextrestored');
  assert.equal(restored, 1);
  raf.run(200);
  assert.ok(rendered > beforeRestore, 'rendering resumes after context restore');
  assert.ok(kit.shadows.renders > stableShadowRenders, 'shadow cache invalidated after restore');

  const report = kit.report();
  assert.equal(report.profile.gpuClass, 'apple');
  assert.ok(report.frames >= rendered);

  kit.dispose();
  assert.equal(canvas.listenerCount('webglcontextlost'), 0);
  assert.equal(renderer.info.autoReset, true, 'HUD restores renderer.info.autoReset');
  assert.equal(renderer.disposed, false, 'caller-owned renderer is preserved by default');
});
